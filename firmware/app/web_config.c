#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "web_config.h"
#include "app.h"
#include "app_config.h"
#include "board_io.h"
#include "ca_store.h"
#include "net_if.h"

#define WEB_MAX_BODY  3300u              /* a pasted CA certificate, URL-encoded */

static fam_config_t *s_cfg;
static uint8_t  s_mac[6];
static uint32_t s_fails, s_lock_start;
static bool     s_locked, s_reboot;
static uint32_t s_saved_at;
static char     s_body[6144];
static char     s_ca[CA_PEM_MAX + 1u];   /* CA text: the stored one, or the one being saved */

/* ----------------------------------------------------------- string builder */

typedef struct { char *buf; size_t cap, len; int err; } sb_t;

static void sb_add(sb_t *b, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (b->err) return;
    va_start(ap, fmt);
    n = vsnprintf(b->buf + b->len, b->cap - b->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= b->cap - b->len) { b->err = 1; return; }
    b->len += (size_t)n;
}

/* Append text with HTML special characters escaped. */
static void sb_esc(sb_t *b, const char *s)
{
    for (; *s; s++) {
        switch (*s) {
        case '&':  sb_add(b, "&amp;");  break;
        case '<':  sb_add(b, "&lt;");   break;
        case '>':  sb_add(b, "&gt;");   break;
        case '"':  sb_add(b, "&quot;"); break;
        case '\'': sb_add(b, "&#39;");  break;
        default:   sb_add(b, "%c", *s); break;
        }
    }
}

/* ------------------------------------------------------------- parsing aids */

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

/* Find "Name:" in the header block (case-insensitive); returns start of value. */
static const char *header(const char *req, const char *hdr_end, const char *name, size_t *vlen)
{
    size_t n = strlen(name);
    const char *p = strstr(req, "\r\n");

    while (p && p < hdr_end) {
        size_t i;
        p += 2;
        for (i = 0; i < n && p + i < hdr_end && lower(p[i]) == lower(name[i]); i++) { }
        if (i == n && p[n] == ':') {
            const char *v = p + n + 1, *e;
            while (*v == ' ') v++;
            e = strstr(v, "\r\n");
            if (!e || e > hdr_end) e = hdr_end;
            *vlen = (size_t)(e - v);
            return v;
        }
        p = strstr(p, "\r\n");
    }
    return NULL;
}

static int b64val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static size_t b64decode(const char *in, size_t n, char *out, size_t cap)
{
    size_t o = 0, i;
    uint32_t acc = 0;
    int bits = 0;

    for (i = 0; i < n && in[i] != '='; i++) {
        int v = b64val((unsigned char)in[i]);
        if (v < 0) return 0;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o + 1 >= cap) return 0;
            out[o++] = (char)((acc >> bits) & 0xFFu);
        }
    }
    out[o] = '\0';
    return o;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = lower(c);
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

/* Get one application/x-www-form-urlencoded field. */
static bool form_get(const char *body, size_t blen, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key), i = 0;

    while (i < blen) {
        size_t start = i, end = i;
        while (end < blen && body[end] != '&') end++;
        if (end - start > kl && strncmp(&body[start], key, kl) == 0 && body[start + kl] == '=') {
            size_t o = 0, j = start + kl + 1;
            while (j < end) {
                int c = (unsigned char)body[j];
                if (c == '+') c = ' ';
                else if (c == '%' && j + 2 < end && hexval(body[j + 1]) >= 0 && hexval(body[j + 2]) >= 0) {
                    c = hexval(body[j + 1]) * 16 + hexval(body[j + 2]);
                    j += 2;
                }
                if (o + 1 >= cap) { out[0] = '\0'; return false; }   /* too long */
                out[o++] = (char)c;
                j++;
            }
            /* spaces or line breaks copied around a value (token, IP) are not part of it */
            while (o > 0u && (out[o - 1u] == ' ' || out[o - 1u] == '\t' || out[o - 1u] == '\r' || out[o - 1u] == '\n')) o--;
            out[o] = '\0';
            {
                size_t s = strspn(out, " \t\r\n");
                if (s > 0u) memmove(out, out + s, o - s + 1u);
            }
            return true;
        }
        i = end + 1;
    }
    out[0] = '\0';
    return false;
}

static bool parse_ip(const char *s, uint8_t ip[4])
{
    unsigned i;

    for (i = 0; i < 4u; i++) {
        unsigned v = 0, digits = 0;
        while (*s >= '0' && *s <= '9' && digits < 3u) { v = v * 10u + (unsigned)(*s++ - '0'); digits++; }
        if (digits == 0u || v > 255u) return false;
        ip[i] = (uint8_t)v;
        if (i < 3u) { if (*s++ != '.') return false; }
    }
    return *s == '\0';
}

static bool chars_ok(const char *s, size_t min, size_t max, bool printable)
{
    size_t n = strlen(s), i;

    if (n < min || n > max) return false;
    for (i = 0; i < n; i++) {
        char c = s[i];
        bool ok = printable ? (c > 0x20 && c < 0x7F)
                            : ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                               (c >= '0' && c <= '9') || c == '-' || c == '_');
        if (!ok) return false;
    }
    return true;
}

/* --------------------------------------------------------------- responses */

static int reply(char *out, size_t cap, int code, const char *ctype, const char *extra, const char *body, size_t blen)
{
    const char *reason = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 401 ? "Unauthorized"
                       : code == 404 ? "Not Found" : code == 429 ? "Too Many Requests" : "Error";
    sb_t b = { out, cap, 0, 0 };

    sb_add(&b, "HTTP/1.1 %d %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %u\r\n"
               "Connection: close\r\nCache-Control: no-store\r\n%s\r\n",
           code, reason, ctype, (unsigned)blen, extra ? extra : "");
    if (b.err || b.len + blen >= cap) {
        return -1;
    }
    memcpy(out + b.len, body, blen);
    return (int)(b.len + blen);
}

static const char k_head[] =
    "<!DOCTYPE html><html dir=\"rtl\" lang=\"fa\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>FAM-GW</title>"
    "<style>body{font-family:Tahoma,sans-serif;margin:16px auto;max-width:640px;padding:0 12px}"
    "h1{font-size:20px}h2{font-size:16px;border-bottom:2px solid #b91c1c;padding-bottom:4px}"
    "table{border-collapse:collapse;width:100%}td{border:1px solid #ddd;padding:4px 8px}"
    "input{width:100%;box-sizing:border-box;padding:6px;direction:ltr}label{display:block;margin-top:10px}"
    "textarea{width:100%;box-sizing:border-box;direction:ltr;font-family:monospace;font-size:12px}"
    ".h{color:#555;font-size:13px}"
    ".on{color:#c00;font-weight:bold}.ok{color:#080}.e{color:#c00}"
    "button{margin-top:16px;padding:8px 20px;background:#b91c1c;color:#fff;border:0}</style></head><body>";

static int page_message(char *out, size_t cap, int code, const char *msg)
{
    sb_t b = { s_body, sizeof s_body, 0, 0 };

    sb_add(&b, "%s<h1>برد پایش اعلام حریق</h1><p class=\"%s\">", k_head, code == 200 ? "ok" : "e");
    sb_esc(&b, msg);
    sb_add(&b, "</p>%s</body></html>", code == 200 ? "" : "<p><a href=\"/\">بازگشت</a></p>");
    return b.err ? -1 : reply(out, cap, code, "text/html", NULL, s_body, b.len);
}

static void ip_str(char *s, size_t n, const uint8_t ip[4]) { snprintf(s, n, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]); }

static int page_main(char *out, size_t cap)
{
    static const char *const names[APP_NUM_CHANNELS] = {
        "آلارم حریق", "خرابی پنل", "قطع برق AC", "ضعف باتری",
        "ورودی 5", "ورودی 6", "ورودی 7", "ورودی 8", "درب جعبه برد" };
    sb_t b = { s_body, sizeof s_body, 0, 0 };
    app_status_t st;
    uint8_t ip[4];
    char t[20];
    unsigned i;
    uint32_t up = bio_millis() / 1000u;

    app_get_status(&st);
    net_get_ip(ip);
    sb_add(&b, "%s<h1>برد پایش اعلام حریق — ", k_head);
    sb_esc(&b, s_cfg->client_id);
    sb_add(&b, "</h1><h2>وضعیت</h2><table>");
    sb_add(&b, "<tr><td>نسخه فریمور</td><td dir=\"ltr\">%s</td></tr>", APP_FW_VERSION);
    sb_add(&b, "<tr><td>MAC</td><td dir=\"ltr\">%02X:%02X:%02X:%02X:%02X:%02X</td></tr>",
           s_mac[0], s_mac[1], s_mac[2], s_mac[3], s_mac[4], s_mac[5]);
    ip_str(t, sizeof t, ip);
    sb_add(&b, "<tr><td>آدرس IP</td><td dir=\"ltr\">%s</td></tr>", t);
    sb_add(&b, "<tr><td>اتصال به سرور</td><td class=\"%s\">%s</td></tr>",
           net_state() == NET_CONNECTED ? "ok" : "e", net_state() == NET_CONNECTED ? "وصل" : "قطع");
    sb_add(&b, "<tr><td>رمزنگاری ارتباط (TLS)</td><td class=\"%s\">%s</td></tr>",
           s_cfg->use_tls ? "ok" : "e", s_cfg->use_tls ? "فعال" : "غیرفعال");
    sb_add(&b, "<tr><td>ولتاژ تغذیه</td><td dir=\"ltr\">%u.%u V</td></tr>", st.v24_dv / 10u, st.v24_dv % 10u);
    sb_add(&b, "<tr><td>رویدادهای ارسال‌نشده</td><td>%u</td></tr>", (unsigned)st.queued);
    sb_add(&b, "<tr><td>رویدادهای گم‌شده</td><td>%lu</td></tr>", (unsigned long)st.dropped);
    sb_add(&b, "<tr><td>زمان روشن بودن</td><td dir=\"ltr\">%lu d %02lu:%02lu</td></tr></table>",
           (unsigned long)(up / 86400u), (unsigned long)((up / 3600u) % 24u), (unsigned long)((up / 60u) % 60u));

    sb_add(&b, "<h2>ورودی‌ها</h2><table>");
    for (i = 0; i < APP_NUM_CHANNELS; i++) {
        bool on = ((st.channels >> i) & 1u) != 0u;
        sb_add(&b, "<tr><td>%s</td><td class=\"%s\">%s</td></tr>", names[i], on ? "on" : "ok", on ? "فعال" : "عادی");
    }
    sb_add(&b, "</table>");

    sb_add(&b, "<h2>تنظیمات</h2><form method=\"post\" action=\"/save\">");
    sb_add(&b, "<label>کد ساختمان<input name=\"id\" maxlength=\"15\" value=\"");
    sb_esc(&b, s_cfg->client_id);
    ip_str(t, sizeof t, s_cfg->server_ip);
    sb_add(&b, "\"></label><label>آدرس IP سرور<input name=\"srv\" value=\"%s\"></label>", t);
    sb_add(&b, "<label>پورت MQTT<input name=\"port\" value=\"%u\"></label>", s_cfg->server_port);
    sb_add(&b, "<label><input name=\"tls\" type=\"checkbox\" value=\"1\" style=\"width:auto\"%s> "
               "اتصال رمزنگاری‌شده TLS (پورت 8883)</label>", s_cfg->use_tls ? " checked" : "");
    sb_add(&b, "<label>Access Token دستگاه<input name=\"token\" type=\"password\" maxlength=\"47\" "
               "placeholder=\"خالی = بدون تغییر\"></label>");
    sb_add(&b, "<label><input name=\"dhcp\" type=\"checkbox\" value=\"1\" style=\"width:auto\"%s> "
               "دریافت خودکار IP (DHCP)</label>", s_cfg->use_dhcp ? " checked" : "");
    ip_str(t, sizeof t, s_cfg->ip);
    sb_add(&b, "<label>IP ثابت<input name=\"ip\" value=\"%s\"></label>", t);
    ip_str(t, sizeof t, s_cfg->mask);
    sb_add(&b, "<label>Subnet Mask<input name=\"mask\" value=\"%s\"></label>", t);
    ip_str(t, sizeof t, s_cfg->gw);
    sb_add(&b, "<label>Gateway<input name=\"gw\" value=\"%s\"></label>", t);
    ip_str(t, sizeof t, s_cfg->ntp_ip);
    sb_add(&b, "<label>سرور زمان (NTP)<input name=\"ntp\" value=\"%s\"></label>", t);
    sb_add(&b, "<label>رمز جدید این صفحه<input name=\"pass\" type=\"password\" maxlength=\"23\" "
               "placeholder=\"خالی = بدون تغییر\"></label>"
               "<label>تکرار رمز جدید<input name=\"pass2\" type=\"password\" maxlength=\"23\"></label>"
               "<button type=\"submit\">ذخیره و ریست برد</button></form>");

    /* server CA certificate: one firmware for every company */
    {
        char info[96];
        size_t n = 0;
        bool stored = ca_store_load(s_ca, sizeof s_ca, &n) && ca_check(s_ca, n, info, sizeof info) == 0;
        if (!stored) {
            ca_builtin_info(info, sizeof info);
        }
        sb_add(&b, "<h2>گواهی سرور (CA)</h2><p>برد فقط به سروری وصل می‌شود که گواهی‌اش را این CA امضا کرده باشد."
                   "</p><p>در حال استفاده: <b>%s</b></p><p class=\"h\" dir=\"ltr\">",
               stored ? "گواهی واردشده در این صفحه" : "گواهی داخلی فریمور");
        sb_esc(&b, info);
        sb_add(&b, "</p><form method=\"post\" action=\"/ca\"><label>گواهی CA سرور شرکت (متن PEM)"
                   "<textarea name=\"ca\" rows=\"8\" placeholder=\"-----BEGIN CERTIFICATE-----\"></textarea></label>"
                   "<p class=\"h\">روی سرور شرکت فایل <span dir=\"ltr\">C:\\Users\\Public\\Documents\\FAM-CA-board.txt</span> "
                   "را با Notepad باز کنید، همهٔ متن را کپی کنید (Ctrl+A و Ctrl+C) و اینجا بچسبانید.</p>"
                   "<button type=\"submit\">ذخیرهٔ گواهی و ریست برد</button></form>");
        if (stored) {
            sb_add(&b, "<form method=\"post\" action=\"/ca\"><input type=\"hidden\" name=\"del\" value=\"1\">"
                       "<button type=\"submit\">حذف گواهی واردشده (استفاده از گواهی داخلی)</button></form>");
        }
    }
    sb_add(&b, "</body></html>");
    return b.err ? -1 : reply(out, cap, 200, "text/html", NULL, s_body, b.len);
}

/* Check and store a pasted CA, or delete the stored one. NULL = done, else an error message. */
static const char *save_ca(const char *body, size_t blen, bool *deleted)
{
    char v[4], info[96];
    size_t n;

    *deleted = false;
    if (form_get(body, blen, "del", v, sizeof v) && strcmp(v, "1") == 0) {
        ca_store_erase();
        *deleted = true;
        bio_log("web: CA entered on the web page deleted\r\n");
        return NULL;
    }
    if (!form_get(body, blen, "ca", s_ca, sizeof s_ca)) {
        return "متن گواهی فرستاده نشد یا خیلی طولانی است.";
    }
    n = strlen(s_ca);
    if (n == 0u) {
        return "متن گواهی خالی است.";
    }
    switch (ca_check(s_ca, n, info, sizeof info)) {
    case 0:
        break;
    case 2:
        return "این گواهی CA نیست (احتمالاً گواهی خود سرور است). متن فایل FAM-CA-board.txt را بچسبانید.";
    default:
        return "متن واردشده گواهی معتبر نیست. همهٔ متن فایل را از -----BEGIN CERTIFICATE----- تا "
               "-----END CERTIFICATE----- کپی کنید.";
    }
    if (!ca_store_save(s_ca, n)) {
        return "ذخیره در حافظه فلش انجام نشد.";
    }
    bio_log("web: CA saved: %s\r\n", info);
    return NULL;
}

static int status_json(char *out, size_t cap)
{
    sb_t b = { s_body, sizeof s_body, 0, 0 };
    app_status_t st;

    app_get_status(&st);
    sb_add(&b, "{\"id\":\"");
    sb_esc(&b, s_cfg->client_id);
    sb_add(&b, "\",\"fw\":\"%s\",\"tls\":%s,\"server\":%s,\"channels\":%u,\"v24\":%u.%u,\"queued\":%u,\"dropped\":%lu,\"uptime_s\":%lu}",
           APP_FW_VERSION, s_cfg->use_tls ? "true" : "false", net_state() == NET_CONNECTED ? "true" : "false", (unsigned)st.channels,
           st.v24_dv / 10u, st.v24_dv % 10u, (unsigned)st.queued, (unsigned long)st.dropped,
           (unsigned long)(bio_millis() / 1000u));
    return b.err ? -1 : reply(out, cap, 200, "application/json", NULL, s_body, b.len);
}

/* Validate the form and save. Returns NULL on success or an error message. */
static const char *save_form(const char *body, size_t blen)
{
    static fam_config_t n;
    char v[64], p2[CFG_PASS_LEN];

    n = *s_cfg;
    if (!form_get(body, blen, "id", v, sizeof v) || !chars_ok(v, 1, CFG_ID_LEN - 1u, false))
        return "کد ساختمان نامعتبر است (فقط حروف لاتین، عدد، - و _ ؛ حداکثر 15 حرف).";
    snprintf(n.client_id, sizeof n.client_id, "%s", v);

    if (!form_get(body, blen, "srv", v, sizeof v) || !parse_ip(v, n.server_ip))
        return "آدرس IP سرور نامعتبر است.";
    if (!form_get(body, blen, "port", v, sizeof v) || v[0] == '\0' || strspn(v, "0123456789") != strlen(v)
        || strlen(v) > 5u || atoi(v) < 1 || atoi(v) > 65535)
        return "پورت نامعتبر است (1 تا 65535).";
    n.server_port = (uint16_t)atoi(v);

    (void)form_get(body, blen, "token", v, sizeof v);
    if (v[0] != '\0') {
        if (!chars_ok(v, 1, CFG_TOKEN_LEN - 1u, false)) return "Access Token نامعتبر است.";
        snprintf(n.token, sizeof n.token, "%s", v);
    }

    n.use_tls = (form_get(body, blen, "tls", v, sizeof v) && strcmp(v, "1") == 0) ? 1u : 0u;
    n.use_dhcp = (form_get(body, blen, "dhcp", v, sizeof v) && strcmp(v, "1") == 0) ? 1u : 0u;
    if (!form_get(body, blen, "ip", v, sizeof v) || !parse_ip(v, n.ip)) {
        if (!n.use_dhcp) return "IP ثابت نامعتبر است.";
    }
    if (!form_get(body, blen, "mask", v, sizeof v) || !parse_ip(v, n.mask)) {
        if (!n.use_dhcp) return "Subnet Mask نامعتبر است.";
    }
    if (!form_get(body, blen, "gw", v, sizeof v) || !parse_ip(v, n.gw)) {
        if (!n.use_dhcp) return "Gateway نامعتبر است.";
    }
    if (!form_get(body, blen, "ntp", v, sizeof v) || !parse_ip(v, n.ntp_ip))
        return "آدرس سرور زمان نامعتبر است.";

    (void)form_get(body, blen, "pass", v, sizeof v);
    (void)form_get(body, blen, "pass2", p2, sizeof p2);
    if (v[0] != '\0' || p2[0] != '\0') {
        if (strcmp(v, p2) != 0) return "رمز جدید و تکرار آن یکی نیستند.";
        if (!chars_ok(v, 8, CFG_PASS_LEN - 1u, true)) return "رمز باید 8 تا 23 حرف لاتین، عدد یا علامت باشد.";
        snprintf(n.admin_pass, sizeof n.admin_pass, "%s", v);
    }

    if (!cfg_save(&n)) return "ذخیره در حافظه فلش انجام نشد.";
    *s_cfg = n;
    return NULL;
}

/* ------------------------------------------------------------------ public */

void web_init(fam_config_t *live, const uint8_t mac[6])
{
    s_cfg = live;
    memcpy(s_mac, mac, 6);
    s_fails = 0;
    s_locked = false;
    s_reboot = false;
}

int web_request_complete(const char *buf, size_t len)
{
    const char *end;
    const char *cl;
    size_t vl;

    if (len == 0u) {
        return 0;                              /* nothing received yet */
    }
    end = strstr(buf, "\r\n\r\n");
    if (!end || (size_t)(end - buf) >= len) {
        return len >= 1400u ? -1 : 0;
    }
    cl = header(buf, end, "Content-Length", &vl);
    if (cl) {
        long n = atol(cl);
        size_t have = len - (size_t)(end + 4 - buf);
        if (n < 0 || n > (long)WEB_MAX_BODY) return -1;
        return have >= (size_t)n ? 1 : 0;
    }
    return 1;
}

int web_handle(const char *req, size_t len, char *out, size_t cap)
{
    const char *hdr_end = strstr(req, "\r\n\r\n");
    const char *auth, *body;
    char cred[64], expect[64];
    size_t vl, blen;
    bool is_get = strncmp(req, "GET ", 4) == 0, is_post = strncmp(req, "POST ", 5) == 0;
    const char *path = is_get ? req + 4 : is_post ? req + 5 : NULL;
    uint32_t now = bio_millis();

    if (!hdr_end || !path) {
        return page_message(out, cap, 400, "درخواست نامعتبر.");
    }

    /* lockout after repeated wrong passwords */
    if (s_locked) {
        if ((uint32_t)(now - s_lock_start) < APP_WEB_LOCKOUT_MS) {
            return page_message(out, cap, 429, "به دلیل رمزهای اشتباه پیاپی، صفحه یک دقیقه قفل است.");
        }
        s_locked = false;
        s_fails = 0;
    }
    auth = header(req, hdr_end, "Authorization", &vl);
    snprintf(expect, sizeof expect, "%s:%s", APP_WEB_USER, s_cfg->admin_pass);
    cred[0] = '\0';
    if (auth && vl >= 7u && strncmp(auth, "Basic ", 6) == 0 &&
        b64decode(auth + 6, vl - 6u, cred, sizeof cred) == 0u) {
        cred[0] = '\0';                        /* bad base64: nothing usable */
    }
    if (!auth || cred[0] == '\0' || strcmp(cred, expect) != 0) {
        if (auth) {
            /* say why on the debug log, without printing the password */
            const char *colon = strchr(cred, ':');
            size_t ul = colon ? (size_t)(colon - cred) : strlen(cred), i = 0;
            const char *pw = colon ? colon + 1 : "";
            const char *want = s_cfg->admin_pass;
            while (pw[i] != '\0' && pw[i] == want[i]) i++;
            if (cred[0] == '\0') {
                bio_log("web login refused: unreadable Authorization header (%u bytes)\r\n", (unsigned)vl);
            } else {
                bio_log("web login refused: user '%.*s', password %u chars, %u match the expected %u\r\n",
                        (int)(ul > 20u ? 20u : ul), cred, (unsigned)strlen(pw), (unsigned)i,
                        (unsigned)strlen(want));
            }
        }
        if (auth && ++s_fails >= APP_WEB_MAX_FAILS) {
            s_locked = true;
            s_lock_start = now;
        }
        {
            static const char msg[] = "رمز لازم است.";
            return reply(out, cap, 401, "text/plain",
                         "WWW-Authenticate: Basic realm=\"FAM-GW\", charset=\"UTF-8\"\r\n", msg, sizeof msg - 1u);
        }
    }
    s_fails = 0;

    if (is_get && (strncmp(path, "/ ", 2) == 0 || strncmp(path, "/index", 6) == 0)) {
        return page_main(out, cap);
    }
    if (is_get && strncmp(path, "/status.json ", 13) == 0) {
        return status_json(out, cap);
    }
    if (is_post && strncmp(path, "/save ", 6) == 0) {
        const char *err;
        body = hdr_end + 4;
        blen = len - (size_t)(body - req);
        err = save_form(body, blen);
        if (err) {
            bio_log("settings not saved (%u bytes of form): %s\r\n", (unsigned)blen, err);
            return page_message(out, cap, 400, err);
        }
        s_reboot = true;
        s_saved_at = now;
        bio_log("settings saved, rebooting\r\n");
        return page_message(out, cap, 200, "تنظیمات ذخیره شد. برد تا چند ثانیه دیگر با تنظیمات جدید راه‌اندازی می‌شود.");
    }
    if (is_post && strncmp(path, "/ca ", 4) == 0) {
        const char *err;
        bool deleted;
        body = hdr_end + 4;
        blen = len - (size_t)(body - req);
        err = save_ca(body, blen, &deleted);
        if (err) {
            bio_log("CA not saved (%u bytes of form): %s\r\n", (unsigned)blen, err);
            return page_message(out, cap, 400, err);
        }
        s_reboot = true;
        s_saved_at = now;
        bio_log("CA %s, rebooting\r\n", deleted ? "deleted" : "saved");
        return page_message(out, cap, 200, deleted
            ? "گواهی واردشده حذف شد. برد تا چند ثانیه دیگر با گواهی داخلی فریمور راه‌اندازی می‌شود."
            : "گواهی ذخیره شد. برد تا چند ثانیه دیگر راه‌اندازی می‌شود و فقط به سرورِ همین CA وصل می‌شود.");
    }
    return page_message(out, cap, 404, "صفحه پیدا نشد.");
}

bool web_reboot_pending(uint32_t *saved_at_ms)
{
    if (s_reboot && saved_at_ms) {
        *saved_at_ms = s_saved_at;
    }
    return s_reboot;
}
