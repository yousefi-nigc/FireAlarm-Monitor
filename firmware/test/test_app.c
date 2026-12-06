/*
 * Unit tests of the application layer with a fake board and fake network.
 * Portable C: runs on a PC (gcc/clang) or in the Keil uVision simulator.
 * Result: g_test_pass / g_test_fail; failing checks are printed via bio_log.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "app_config.h"
#include "board_io.h"
#include "boot_core.h"
#include "crc32.h"
#include "ca_store.h"
#include "config_store.h"
#include "event_log.h"
#include "event_queue.h"
#include "flash_if.h"
#include "inputs.h"
#include "net_if.h"
#include "ota.h"
#include "ota_layout.h"
#include "telemetry.h"
#include "web_config.h"

volatile int g_test_pass, g_test_fail, g_test_done;
volatile int g_first_fail_line;

#define CHECK(c) do { if (c) { g_test_pass++; } else { g_test_fail++; \
    if (!g_first_fail_line) g_first_fail_line = __LINE__; \
    printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ------------------------------------------------------------ fake board */
static uint32_t f_now;
static uint16_t f_channels;
static uint16_t f_v24_raw = 3080;     /* about 27.3 V */
static uint64_t f_unix;
static bool     f_leds[4];
static int      f_reboots;

uint32_t bio_millis(void) { return f_now; }
uint16_t bio_read_channels(void) { return f_channels; }
bool bio_factory_button(void) { return false; }
uint16_t bio_read_v24_raw(void) { return f_v24_raw; }
void bio_led(bio_led_t led, bool on) { f_leds[led] = on; }
void bio_watchdog_kick(void) { }
void bio_tick_1ms(void) { }
uint64_t bio_unix_ms(void) { return f_unix ? f_unix + f_now : 0; }
void bio_set_unix_ms(uint64_t ms) { f_unix = ms - f_now; }
bool bio_read_mac(uint8_t mac[6]) { static const uint8_t m[6] = {0,4,0xA3,1,2,3}; memcpy(mac, m, 6); return true; }
void bio_reboot(void) { f_reboots++; }
const char *bio_boot_reason(void) { return "power_on"; }
void bio_log(const char *fmt, ...) { (void)fmt; }

/* ------------------------------------------------- fake NOR flash
 * Two windows of a large chip: 16 KB at 0 (event log) and 8 KB at
 * APP_CFG_BASE (settings). Anything else is out of range. */
#define FAKE_FLASH_SIZE (4u * FL_SECTOR_SIZE)
#define FAKE_CFG_SIZE   (2u * FL_SECTOR_SIZE)
static uint8_t f_flash[FAKE_FLASH_SIZE];
static uint8_t f_cfg_flash[FAKE_CFG_SIZE];
#define FAKE_OTA_SIZE   (4u * FL_SECTOR_SIZE)    /* header sector + 12 KB image */
static uint8_t f_ota_flash[FAKE_OTA_SIZE];
#define FAKE_BAK_SIZE   (4u * FL_SECTOR_SIZE)    /* backup header + 12 KB */
static uint8_t f_bak_flash[FAKE_BAK_SIZE];
static bool    f_flash_present = true;
static uint8_t f_ca_flash[FL_SECTOR_SIZE];       /* CA entered on the web page */
static bool    f_bak_silent_fault;               /* backup writes silently lose a bit */

static void fake_flash_erase_all(void) { memset(f_flash, 0xFF, sizeof f_flash); memset(f_cfg_flash, 0xFF, sizeof f_cfg_flash); memset(f_ota_flash, 0xFF, sizeof f_ota_flash); memset(f_bak_flash, 0xFF, sizeof f_bak_flash); memset(f_ca_flash, 0xFF, sizeof f_ca_flash); }

static uint8_t *fmap(uint32_t addr, uint32_t len)
{
    if (addr + len <= FAKE_FLASH_SIZE) return &f_flash[addr];
    if (addr >= APP_CFG_BASE && addr + len <= APP_CFG_BASE + FAKE_CFG_SIZE) return &f_cfg_flash[addr - APP_CFG_BASE];
    if (addr >= APP_CA_BASE && addr + len <= APP_CA_BASE + FL_SECTOR_SIZE) return &f_ca_flash[addr - APP_CA_BASE];
    if (addr >= OTA_EXT_HDR && addr + len <= OTA_EXT_HDR + FAKE_OTA_SIZE) return &f_ota_flash[addr - OTA_EXT_HDR];
    if (addr >= OTA_EXT_BAK_HDR && addr + len <= OTA_EXT_BAK_HDR + FAKE_BAK_SIZE) return &f_bak_flash[addr - OTA_EXT_BAK_HDR];
    return NULL;
}

bool fl_init(uint32_t *size_bytes) { *size_bytes = FAKE_FLASH_SIZE; return f_flash_present; }
bool fl_read(uint32_t addr, void *buf, uint32_t len)
{
    uint8_t *m = fmap(addr, len);
    if (!m) return false;
    memcpy(buf, m, len);
    return true;
}
bool fl_program(uint32_t addr, const void *buf, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint8_t *m = fmap(addr, len);
    uint32_t i;
    if (!m || (addr % FL_PAGE_SIZE) + len > FL_PAGE_SIZE) return false;
    for (i = 0; i < len; i++) m[i] &= p[i];      /* NOR: only 1 -> 0 */
    if (f_bak_silent_fault && addr >= OTA_EXT_BACKUP && len) m[0] |= 0x01u;   /* bit not written, no error */
    return true;
}
bool fl_erase_sector(uint32_t addr)
{
    uint8_t *m;
    addr &= ~(FL_SECTOR_SIZE - 1u);
    m = fmap(addr, FL_SECTOR_SIZE);
    if (!m) return false;
    memset(m, 0xFF, FL_SECTOR_SIZE);
    return true;
}

/* --------------------------------------- fake certificate check (mbedTLS) */
int ca_check(const char *pem, size_t len, char *info, size_t cap)
{
    (void)len;
    if (cap) snprintf(info, cap, "CN=Test CA");
    if (strstr(pem, "-----BEGIN CERTIFICATE-----") == NULL) return 1;
    return strstr(pem, "SERVER") ? 2 : 0;
}
void ca_builtin_info(char *info, size_t cap) { snprintf(info, cap, "CN=Built-in CA"); }

/* ---------------------------------------------------------- fake network */
static net_state_t f_net = NET_DOWN;
static char  f_last_topic[48], f_last_payload[400];
static char  f_log[3000];                 /* every publish: "topic payload|" */
static int   f_subs;
static bool  f_chunk_req;
static unsigned long f_req_id, f_req_n;
static int   f_publish_count, f_attr_count;

void net_init(const net_config_t *cfg, const uint8_t mac[6]) { (void)cfg; (void)mac; }
void net_poll(void) { }
net_state_t net_state(void) { return f_net; }
void net_get_ip(uint8_t ip[4]) { ip[0] = 10; ip[1] = 0; ip[2] = 0; ip[3] = 7; }
void net_tick_1ms(void) { }
bool net_publish(const char *topic, const char *payload, size_t len)
{
    if (f_net != NET_CONNECTED) return false;
    snprintf(f_last_topic, sizeof f_last_topic, "%s", topic);
    snprintf(f_last_payload, sizeof f_last_payload, "%.*s", (int)len, payload);
    if (strcmp(topic, APP_TOPIC_ATTRIBUTES) == 0) f_attr_count++; else f_publish_count++;
    if (strlen(f_log) + strlen(topic) + len + 3u < sizeof f_log) {
        strcat(f_log, topic); strcat(f_log, " "); strncat(f_log, payload, len); strcat(f_log, "|");
    }
    if (sscanf(topic, "v2/fw/request/%lu/chunk/%lu", &f_req_id, &f_req_n) == 2) f_chunk_req = true;
    return true;
}
void net_set_rx_handler(net_rx_cb_t cb) { (void)cb; }
bool net_subscribe(const char *topic_filter) { (void)topic_filter; f_subs++; return f_net == NET_CONNECTED; }

static void run_ms(uint32_t ms) { uint32_t end = f_now + ms; while (f_now < end) { f_now += 5; app_poll(); } }

/* ------------------------------------------------------------------ tests */
static void test_debounce(void)
{
    inputs_t in;
    inputs_init(&in, 9, 200, 0x000);
    CHECK(inputs_update(&in, 0x001, 1000) == 0);       /* first sample of change */
    CHECK(inputs_update(&in, 0x001, 1150) == 0);       /* not stable long enough */
    CHECK(inputs_update(&in, 0x001, 1200) == 0x001);   /* 200 ms -> confirmed    */
    CHECK(inputs_state(&in) == 0x001);
    /* a 100 ms glitch is ignored */
    CHECK(inputs_update(&in, 0x000, 2000) == 0);
    CHECK(inputs_update(&in, 0x001, 2100) == 0);
    CHECK(inputs_update(&in, 0x000, 2150) == 0);
    CHECK(inputs_update(&in, 0x001, 2250) == 0);
    CHECK(inputs_state(&in) == 0x001);
    /* millis wrap-around */
    inputs_init(&in, 9, 200, 0);
    CHECK(inputs_update(&in, 0x100, 0xFFFFFF00u) == 0);
    CHECK(inputs_update(&in, 0x100, 0x00000010u) == 0x100);
}

static void test_queue(void)
{
    static event_queue_t q;
    fam_event_t e, o;
    unsigned i;
    eq_init(&q);
    CHECK(!eq_peek(&q, &o));
    for (i = 0; i < APP_EVENT_QUEUE_LEN + 3u; i++) { e.ts_ms = i; e.channels = 0; e.v24_dv = 0; eq_push(&q, &e); }
    CHECK(eq_count(&q) == APP_EVENT_QUEUE_LEN);
    CHECK(q.dropped == 3u);
    CHECK(eq_peek(&q, &o) && o.ts_ms == 3u);            /* oldest kept is #3 */
    eq_pop(&q);
    CHECK(eq_peek(&q, &o) && o.ts_ms == 4u);
}

static void test_json(void)
{
    char b[300];
    fam_event_t e;
    uint8_t mac[6] = {0x00, 0x04, 0xA3, 0x12, 0x34, 0x56}, ip[4] = {10, 20, 30, 40};
    e.ts_ms = 1763290000123ull; e.channels = 0x101; e.v24_dv = 272;
    CHECK(tm_build_telemetry(b, sizeof b, &e) > 0);
    CHECK(strcmp(b, "{\"ts\":1763290000123,\"values\":{\"fire\":1,\"fault\":0,\"ac_fail\":0,"
                    "\"battery_low\":0,\"in5\":0,\"in6\":0,\"in7\":0,\"in8\":0,\"tamper\":1,"
                    "\"v24\":27.2}}") == 0);
    e.ts_ms = 0; e.channels = 0x002;
    CHECK(tm_build_telemetry(b, sizeof b, &e) > 0);
    CHECK(strncmp(b, "{\"fire\":0,\"fault\":1,", 20) == 0);
    CHECK(tm_build_telemetry(b, 20, &e) == -1);          /* too small */
    CHECK(tm_build_attributes(b, sizeof b, "0.1.0", mac, ip, "power_on") > 0);
    CHECK(strcmp(b, "{\"fw_version\":\"0.1.0\",\"mac\":\"00:04:A3:12:34:56\","
                    "\"ip\":\"10.20.30.40\",\"boot_reason\":\"power_on\"}") == 0);
    CHECK(tm_v24_from_adc(0) == 0);
    CHECK(tm_v24_from_adc(3373) == 299);   /* 3373/4095*3.3*11 = 29.9 V */
    CHECK(tm_v24_from_adc(2730) == 242);   /* 24.2 V */
}

static fam_event_t ev(uint64_t ts) { fam_event_t e; e.ts_ms = ts; e.channels = (uint16_t)(ts & 0x1FF); e.v24_dv = 270; return e; }

static void test_elog(void)
{
    static event_log_t lg;
    fam_event_t e, o;
    uint32_t i;

    /* basic order and persistence across a reboot */
    fake_flash_erase_all();
    CHECK(elog_init(&lg, 0, 64));                 /* clipped to the 4 sectors present */
    CHECK(lg.nrec == 4u * ELOG_REC_PER_SECTOR);
    CHECK(elog_count(&lg) == 0u && !elog_peek(&lg, &o));
    for (i = 1; i <= 3u; i++) { e = ev(i); elog_push(&lg, &e); }
    CHECK(elog_count(&lg) == 3u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 1u && o.channels == 1u && o.v24_dv == 270u);
    elog_pop(&lg);
    CHECK(elog_init(&lg, 0, 64));                 /* reboot */
    CHECK(elog_count(&lg) == 2u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 2u);   /* sent record is not resent */
    elog_pop(&lg); elog_pop(&lg);
    CHECK(elog_count(&lg) == 0u && !elog_peek(&lg, &o));
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 0u);
    e = ev(4); elog_push(&lg, &e);                /* sequence continues after reboot */
    CHECK(lg.seq == 4u);

    /* wrap-around: 600 events into 512 slots drops the oldest sector (128) */
    fake_flash_erase_all();
    CHECK(elog_init(&lg, 0, 64));
    for (i = 0; i < 600u; i++) { e = ev(i); elog_push(&lg, &e); }
    CHECK(elog_dropped(&lg) == 128u);
    CHECK(elog_count(&lg) == 472u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 128u);
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 472u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 128u);

    /* power loss in the middle of a write: torn record is ignored */
    fake_flash_erase_all();
    CHECK(elog_init(&lg, 0, 64));
    e = ev(10); elog_push(&lg, &e);
    e = ev(11); elog_push(&lg, &e);
    { uint8_t torn[8] = { 0xFE, 0x01, 0xFF, 0xFF, 0x02, 0x00, 0x00, 0x00 };
      CHECK(fl_program(2u * ELOG_REC_SIZE, torn, sizeof torn)); }
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 2u);
    e = ev(12); elog_push(&lg, &e);               /* skips the damaged slot */
    CHECK(lg.head == 4u);
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 3u);
    elog_pop(&lg); elog_pop(&lg);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 12u);

    /* no flash chip: RAM fallback */
    f_flash_present = false;
    CHECK(!elog_init(&lg, 0, 64));
    e = ev(20); elog_push(&lg, &e);
    CHECK(elog_count(&lg) == 1u && elog_peek(&lg, &o) && o.ts_ms == 20u);
    elog_pop(&lg);
    CHECK(elog_count(&lg) == 0u);
    f_flash_present = true;
}

static const uint8_t k_mac[6] = { 0, 4, 0xA3, 1, 2, 3 };

static void test_config(void)
{
    static fam_config_t c;

    fake_flash_erase_all();
    CHECK(!cfg_load(&c, k_mac));                          /* empty flash: defaults */
    CHECK(strcmp(c.client_id, APP_DEFAULT_CLIENT_ID) == 0);
    CHECK(strcmp(c.admin_pass, "FAM-010203") == 0);       /* from the MAC */
    CHECK(c.server_port == APP_DEFAULT_SERVER_PORT);
    CHECK(c.use_tls == (APP_DEFAULT_USE_TLS ? 1u : 0u));
    snprintf(c.client_id, sizeof c.client_id, "TEH-007");
    CHECK(cfg_save(&c));
    memset(&c, 0, sizeof c);
    CHECK(cfg_load(&c, k_mac) && strcmp(c.client_id, "TEH-007") == 0);
    snprintf(c.client_id, sizeof c.client_id, "TEH-008");
    CHECK(cfg_save(&c));                                  /* goes to the other sector */
    CHECK(cfg_load(&c, k_mac) && strcmp(c.client_id, "TEH-008") == 0);
    f_cfg_flash[FL_SECTOR_SIZE + 20u] ^= 0x01u;           /* damage the newest copy */
    CHECK(cfg_load(&c, k_mac) && strcmp(c.client_id, "TEH-007") == 0);
    cfg_erase();
    CHECK(!cfg_load(&c, k_mac));
}

static char g_req[1536], g_resp[6144];

static int http(const char *method_path, const char *auth_b64, const char *body)
{
    int n;
    if (body) {
        n = snprintf(g_req, sizeof g_req, "%s HTTP/1.1\r\nHost: fam\r\n%s%s%s"
                     "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %u\r\n\r\n%s",
                     method_path, auth_b64 ? "Authorization: Basic " : "", auth_b64 ? auth_b64 : "",
                     auth_b64 ? "\r\n" : "", (unsigned)strlen(body), body);
    } else {
        n = snprintf(g_req, sizeof g_req, "%s HTTP/1.1\r\nHost: fam\r\n%s%s%s\r\n", method_path,
                     auth_b64 ? "Authorization: Basic " : "", auth_b64 ? auth_b64 : "", auth_b64 ? "\r\n" : "");
    }
    if (web_request_complete(g_req, (size_t)n) != 1) return -2;
    n = web_handle(g_req, (size_t)n, g_resp, sizeof g_resp);
    if (n < 0) return -1;
    g_resp[n] = '\0';
    return atoi(g_resp + 9);                              /* status code after "HTTP/1.1 " */
}

#define AUTH_DEFAULT "YWRtaW46RkFNLTAxMDIwMw=="           /* admin:FAM-010203 */
#define AUTH_WRONG   "YWRtaW46d3JvbmdwYXNz"               /* admin:wrongpass  */
#define AUTH_NEW     "YWRtaW46TmV3UGFzczEyMw=="           /* admin:NewPass123 */
#define FORM_OK      "id=TEH-042&srv=10.1.2.3&port=1883&token=abcDEF123&dhcp=1&ip=&mask=&gw=&ntp=10.1.2.1&pass=&pass2="

static void test_web(void)
{
    static fam_config_t c, chk;
    uint32_t t;
    int i;

    fake_flash_erase_all();
    f_now = 5000; f_net = NET_CONNECTED;
    (void)cfg_load(&c, k_mac);
    web_init(&c, k_mac);

    /* request framing */
    CHECK(web_request_complete("GET / HTTP/1.1\r\nHost: x", 23) == 0);
    { const char *p = "POST /save HTTP/1.1\r\nContent-Length: 20\r\n\r\nid=TE";
      CHECK(web_request_complete(p, strlen(p)) == 0); }

    /* authentication */
    CHECK(http("GET /", NULL, NULL) == 401);
    CHECK(strstr(g_resp, "WWW-Authenticate: Basic") != NULL);
    CHECK(http("GET /", AUTH_WRONG, NULL) == 401);
    CHECK(http("GET /", AUTH_DEFAULT, NULL) == 200);
    CHECK(strstr(g_resp, "TEH-000") != NULL);
    CHECK(strstr(g_resp, APP_DEFAULT_TOKEN) == NULL);     /* secrets never shown */
    CHECK(strstr(g_resp, "FAM-010203") == NULL);
    CHECK(strstr(g_resp, "dir=\"rtl\"") != NULL);
    CHECK(strstr(g_resp, "name=\"tls\"") != NULL && strstr(g_resp, "checked") != NULL);
    CHECK(http("GET /status.json", AUTH_DEFAULT, NULL) == 200);
    CHECK(strstr(g_resp, "\"tls\":true") != NULL);
    CHECK(strstr(g_resp, "\"id\":\"TEH-000\"") != NULL);
    CHECK(http("GET /nothing", AUTH_DEFAULT, NULL) == 404);

    /* save valid settings */
    CHECK(!web_reboot_pending(NULL));
    CHECK(http("POST /save", AUTH_DEFAULT, FORM_OK) == 200);
    CHECK(web_reboot_pending(&t) && t == f_now);
    CHECK(strcmp(c.client_id, "TEH-042") == 0 && strcmp(c.token, "abcDEF123") == 0);
    CHECK(c.server_ip[0] == 10 && c.server_ip[3] == 3 && c.use_dhcp == 1u && c.ntp_ip[3] == 1);
    CHECK(strcmp(c.admin_pass, "FAM-010203") == 0);       /* empty = unchanged */
    CHECK(c.use_tls == 0u);                               /* box not ticked in FORM_OK */
    CHECK(cfg_load(&chk, k_mac) && strcmp(chk.client_id, "TEH-042") == 0 && strcmp(chk.token, "abcDEF123") == 0);

    /* invalid input is rejected and nothing changes */
    CHECK(http("POST /save", AUTH_DEFAULT, "id=TEH-042&srv=10.1.2&port=1883&dhcp=1&ntp=10.1.2.1") == 400);
    CHECK(http("POST /save", AUTH_DEFAULT, "id=%3Cscript%3E&srv=10.1.2.3&port=1883&dhcp=1&ntp=10.1.2.1") == 400);
    CHECK(http("POST /save", AUTH_DEFAULT, "id=TEH-042&srv=10.1.2.3&port=70000&dhcp=1&ntp=10.1.2.1") == 400);
    CHECK(http("POST /save", AUTH_DEFAULT, "id=TEH-042&srv=10.1.2.3&port=1883&ip=&mask=&gw=&ntp=10.1.2.1") == 400);
    CHECK(http("POST /save", AUTH_DEFAULT, "id=TEH-042&srv=10.1.2.3&port=1883&dhcp=1&ntp=10.1.2.1&pass=NewPass123&pass2=Other123") == 400);
    CHECK(http("POST /save", AUTH_DEFAULT, "id=TEH-042&srv=10.1.2.3&port=1883&dhcp=1&ntp=10.1.2.1&pass=short&pass2=short") == 400);
    CHECK(strcmp(c.client_id, "TEH-042") == 0 && c.server_ip[3] == 3);

    /* static IP and password change */
    CHECK(http("POST /save", AUTH_DEFAULT,
               "id=TEH-043&srv=10.1.2.3&port=1883&ip=10.1.2.50&mask=255.255.255.0&gw=10.1.2.1&ntp=10.1.2.1"
               "&pass=NewPass123&pass2=NewPass123&tls=1") == 200);
    CHECK(c.use_tls == 1u);
    CHECK(c.use_dhcp == 0u && c.ip[3] == 50 && c.gw[3] == 1);
    CHECK(strcmp(c.token, "abcDEF123") == 0);             /* token kept */
    CHECK(http("GET /", AUTH_DEFAULT, NULL) == 401);      /* old password no longer works */
    CHECK(http("GET /", AUTH_NEW, NULL) == 200);

    /* lockout after 5 wrong passwords, released after one minute */
    for (i = 0; i < 5; i++) (void)http("GET /", AUTH_WRONG, NULL);
    CHECK(http("GET /", AUTH_NEW, NULL) == 429);
    f_now += APP_WEB_LOCKOUT_MS + 1u;
    CHECK(http("GET /", AUTH_NEW, NULL) == 200);

    /* spaces and line breaks copied around a value are dropped */
    CHECK(http("POST /save", AUTH_NEW,
               "id=TEH-043&srv=+10.1.2.3+&port=1883&ip=10.1.2.50&mask=255.255.255.0&gw=10.1.2.1&ntp=10.1.2.1"
               "&token=%20tok123ABC%0D%0A&tls=1") == 200);
    CHECK(strcmp(c.token, "tok123ABC") == 0 && c.server_ip[3] == 3);

    /* server CA: built-in until one is entered, checked, stored, deleted */
    {
        static char pem[CA_PEM_MAX + 1u];
        size_t n = 0;
        CHECK(http("GET /", AUTH_NEW, NULL) == 200);
        CHECK(strstr(g_resp, "گواهی داخلی فریمور") != NULL && strstr(g_resp, "CN=Built-in CA") != NULL);
        CHECK(strstr(g_resp, "name=\"del\"") == NULL);
        CHECK(!ca_store_load(pem, sizeof pem, &n));
        CHECK(http("POST /ca", AUTH_NEW, "ca=hello") == 400);
        CHECK(http("POST /ca", AUTH_NEW, "ca=") == 400);
        CHECK(http("POST /ca", AUTH_NEW,
                   "ca=-----BEGIN+CERTIFICATE-----%0D%0ASERVER%2B%2F%3D%0D%0A-----END+CERTIFICATE-----") == 400);
        CHECK(!ca_store_load(pem, sizeof pem, &n));
        CHECK(http("POST /ca", AUTH_NEW,
                   "ca=%0D%0A-----BEGIN+CERTIFICATE-----%0D%0AMIIB%2B%2F%3D%0D%0A-----END+CERTIFICATE-----%0D%0A") == 200);
        CHECK(ca_store_load(pem, sizeof pem, &n)
              && strcmp(pem, "-----BEGIN CERTIFICATE-----\r\nMIIB+/=\r\n-----END CERTIFICATE-----") == 0
              && n == strlen(pem));
        CHECK(http("GET /", AUTH_NEW, NULL) == 200);
        CHECK(strstr(g_resp, "گواهی واردشده در این صفحه") != NULL && strstr(g_resp, "name=\"del\"") != NULL);
        f_ca_flash[FL_PAGE_SIZE + 3] ^= 0x01u;           /* damaged text: crc fails, built-in again */
        CHECK(!ca_store_load(pem, sizeof pem, &n));
        f_ca_flash[FL_PAGE_SIZE + 3] ^= 0x01u;
        CHECK(ca_store_load(pem, sizeof pem, &n));
        CHECK(http("POST /ca", AUTH_NEW, "del=1") == 200);
        CHECK(!ca_store_load(pem, sizeof pem, &n));
    }
}

/* ------------------------------------------------ OTA + bootloader tests */
#define IMG_SIZE 6000u
static uint8_t g_img[IMG_SIZE];
static uint8_t f_int[16384];                       /* fake internal application flash */
static int     f_kicks;
static bool    f_int_fail;

static bool fi_erase(uint32_t a, uint32_t n) { if (a < OTA_APP_BASE || a - OTA_APP_BASE + n > sizeof f_int) return false; memset(&f_int[a - OTA_APP_BASE], 0xFF, n); return true; }
static bool fi_prog(uint32_t a, const void *b, uint32_t n)
{
    const uint8_t *p = (const uint8_t *)b; uint32_t i;
    if (f_int_fail || a < OTA_APP_BASE || a - OTA_APP_BASE + n > sizeof f_int) return false;
    for (i = 0; i < n; i++) f_int[a - OTA_APP_BASE + i] &= p[i];
    return true;
}
static bool fi_read(uint32_t a, void *b, uint32_t n) { memcpy(b, &f_int[a - OTA_APP_BASE], n); return true; }
static void f_kick(void) { f_kicks++; }
static const boot_ops_t k_boot = { fl_read, fl_program, fl_erase_sector, fi_erase, fi_prog, fi_read, f_kick, OTA_APP_BASE, sizeof f_int };

static void make_image(void)
{
    uint32_t i, sp = 0x20001000u, rst = OTA_APP_BASE + 0x101u;
    for (i = 0; i < IMG_SIZE; i++) g_img[i] = (uint8_t)(i * 7u + 3u);
    memcpy(&g_img[0], &sp, 4);
    memcpy(&g_img[4], &rst, 4);
}

static void attrs(const char *title, const char *ver, uint32_t size, const char *cks, const char *algo)
{
    char js[300];
    int n = snprintf(js, sizeof js, "{\"shared\":{\"fw_title\":\"%s\",\"fw_version\":\"%s\",\"fw_size\":%lu,"
                     "\"fw_checksum\":\"%s\",\"fw_checksum_algorithm\":\"%s\"}}", title, ver, (unsigned long)size, cks, algo);
    ota_on_message("v1/devices/me/attributes/response/1", 35, (const uint8_t *)js, (size_t)n);
}

/* Answer chunk requests like ThingsBoard until none is pending. */
static int serve_chunks(int max)
{
    int served = 0;
    while (f_chunk_req && served < max) {
        char topic[48];
        uint32_t off = (uint32_t)f_req_n * OTA_CHUNK_SIZE;
        uint32_t n = (IMG_SIZE - off) < OTA_CHUNK_SIZE ? (IMG_SIZE - off) : OTA_CHUNK_SIZE;
        int tl = snprintf(topic, sizeof topic, "v2/fw/response/%lu/chunk/%lu", f_req_id, f_req_n);
        f_chunk_req = false;
        ota_on_message(topic, (size_t)tl, &g_img[off], n);
        served++;
    }
    return served;
}

static uint8_t ota_state_byte(void) { return f_ota_flash[OTA_STATE_OFFSET]; }

static void test_ota(void)
{
    char cks[12], cks_le[12];
    uint32_t crc, t;
    ota_hdr_t h;

    make_image();
    crc = crc32_calc(g_img, IMG_SIZE);
    snprintf(cks, sizeof cks, "%08lx", (unsigned long)crc);
    snprintf(cks_le, sizeof cks_le, "%02x%02x%02x%02x", (unsigned)(crc & 0xFF), (unsigned)((crc >> 8) & 0xFF),
             (unsigned)((crc >> 16) & 0xFF), (unsigned)(crc >> 24));

    /* connect: subscriptions, current version, attribute request */
    fake_flash_erase_all();
    f_now = 1000; f_net = NET_CONNECTED; f_log[0] = '\0'; f_subs = 0; f_chunk_req = false;
    ota_init();
    ota_on_connect();
    CHECK(f_subs == 3);
    CHECK(strstr(f_log, "\"current_fw_version\":\"" APP_FW_VERSION "\"") != NULL);
    CHECK(strstr(f_log, "v1/devices/me/attributes/request/1 {\"sharedKeys\"") != NULL);

    /* same version as running: nothing happens */
    f_log[0] = '\0';
    attrs(OTA_TITLE, APP_FW_VERSION, IMG_SIZE, cks, "CRC32");
    CHECK(f_log[0] == '\0' && !ota_busy());

    /* full download of a new version (checksum in little-endian hex, as some servers send it) */
    attrs(OTA_TITLE, "0.2.0-t", IMG_SIZE, cks_le, "CRC32");
    CHECK(ota_busy() && strstr(f_log, "DOWNLOADING") != NULL);
    CHECK(serve_chunks(20) == 6);                         /* 6000 bytes = 6 chunks */
    CHECK(!ota_busy());
    CHECK(strstr(f_log, "VERIFIED") != NULL && strstr(f_log, "UPDATING") != NULL);
    CHECK(strstr(f_log, "FAILED") == NULL);
    CHECK(ota_reboot_pending(&t));
    memcpy(&h, f_ota_flash, sizeof h);
    CHECK(h.magic == OTA_MAGIC && h.size == IMG_SIZE && h.crc == crc && strcmp(h.version, "0.2.0-t") == 0);
    CHECK(h.state == OTA_ST_READY);

    /* bootloader installs it */
    memset(f_int, 0x5A, sizeof f_int);                    /* old application */
    f_kicks = 0;
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    CHECK(memcmp(f_int, g_img, IMG_SIZE) == 0);
    CHECK(ota_state_byte() == OTA_ST_INSTALLED);
    CHECK(f_kicks > 0);
    CHECK(boot_check_and_install(&k_boot) == BOOT_TRIAL);     /* unconfirmed: trial boot */

    /* the new application reports UPDATED once and confirms */
    {
        ota_hdr_t hh;
        memcpy(&hh, f_ota_flash, sizeof hh);
        memset(hh.version, 0, sizeof hh.version);
        strcpy(hh.version, APP_FW_VERSION);               /* pretend we are the new version */
        hh.hdr_crc = crc32_calc(&hh, OTA_HDR_CRC_LEN);
        memset(f_ota_flash, 0xFF, FL_SECTOR_SIZE);
        memcpy(f_ota_flash, &hh, sizeof hh);
    }
    ota_init();
    f_log[0] = '\0';
    ota_on_connect();
    CHECK(strstr(f_log, "\"fw_state\":\"UPDATED\"") != NULL);
    CHECK(ota_state_byte() == OTA_ST_CONFIRMED);
    ota_init();
    f_log[0] = '\0';
    ota_on_connect();
    CHECK(strstr(f_log, "UPDATED") == NULL);              /* reported only once */

    /* wrong checksum: FAILED, nothing marked READY */
    fake_flash_erase_all();
    ota_init(); f_log[0] = '\0'; f_chunk_req = false;
    attrs(OTA_TITLE, "0.3.0", IMG_SIZE, "12345678", "CRC32");
    serve_chunks(20);
    CHECK(strstr(f_log, "checksum mismatch") != NULL && !ota_reboot_pending(NULL));
    CHECK(ota_state_byte() == 0xFFu);

    /* wrong title and unsupported algorithm are refused before downloading */
    ota_init(); f_log[0] = '\0'; f_chunk_req = false;
    attrs("OTHER-DEVICE", "0.3.0", IMG_SIZE, cks, "CRC32");
    CHECK(strstr(f_log, "wrong firmware title") != NULL && !f_chunk_req);
    ota_init(); f_log[0] = '\0';
    attrs(OTA_TITLE, "0.3.0", IMG_SIZE, "abc", "SHA256");
    CHECK(strstr(f_log, "CRC32") != NULL && !f_chunk_req);

    /* image linked for the wrong address is refused */
    {
        uint32_t bad = 0x08000101u, c2;
        char k2[12];
        memcpy(&g_img[4], &bad, 4);
        c2 = crc32_calc(g_img, IMG_SIZE);
        snprintf(k2, sizeof k2, "%08lx", (unsigned long)c2);
        ota_init(); f_log[0] = '\0'; f_chunk_req = false;
        attrs(OTA_TITLE, "0.3.0", IMG_SIZE, k2, "CRC32");
        serve_chunks(20);
        CHECK(strstr(f_log, "0x08008000") != NULL && !ota_reboot_pending(NULL));
        make_image();
    }

    /* server stops answering: retried, then FAILED */
    ota_init(); f_log[0] = '\0'; f_chunk_req = false;
    attrs(OTA_TITLE, "0.4.0", IMG_SIZE, cks, "CRC32");
    serve_chunks(2);
    f_chunk_req = false;
    for (t = 0; t < 5u; t++) { f_now += OTA_CHUNK_TIMEOUT + 1u; ota_poll(f_now); }
    CHECK(strstr(f_log, "chunk timeout") != NULL && !ota_busy());

    /* link lost during download: waits, then resumes where it stopped */
    ota_init(); f_log[0] = '\0'; f_chunk_req = false;
    attrs(OTA_TITLE, "0.5.0", IMG_SIZE, cks, "CRC32");
    serve_chunks(3);
    f_net = NET_LINK_UP; f_chunk_req = false;
    for (t = 0; t < 10u; t++) { f_now += OTA_CHUNK_TIMEOUT + 1u; ota_poll(f_now); }
    CHECK(ota_busy());                                    /* no timeout while offline */
    f_net = NET_CONNECTED;
    attrs(OTA_TITLE, "0.5.0", IMG_SIZE, cks, "CRC32");     /* re-announced after reconnect */
    ota_poll(f_now);
    CHECK(f_chunk_req && f_req_n == 3u);
    serve_chunks(20);
    CHECK(ota_reboot_pending(NULL) && strstr(f_log, "FAILED") == NULL);

    /* bootloader: corrupted image is refused and marked BAD, old app kept */
    f_ota_flash[FL_SECTOR_SIZE + 100u] ^= 0xFFu;
    memset(f_int, 0x5A, sizeof f_int);
    CHECK(boot_check_and_install(&k_boot) == BOOT_BAD_IMAGE);
    CHECK(ota_state_byte() == OTA_ST_BAD && f_int[0] == 0x5Au);

    /* bootloader: copy fails -> stays READY for the next boot */
    fake_flash_erase_all();
    ota_init(); f_log[0] = '\0'; f_chunk_req = false;
    attrs(OTA_TITLE, "0.6.0", IMG_SIZE, cks, "CRC32");
    serve_chunks(20);
    f_int_fail = true;
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALL_FAILED);
    CHECK(ota_state_byte() == OTA_ST_READY);
    f_int_fail = false;
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);   /* next boot succeeds */

    CHECK(boot_vectors_ok(0x20020000u, 0x08008101u, OTA_APP_BASE, OTA_APP_MAX_SIZE));
    CHECK(!boot_vectors_ok(0xFFFFFFFFu, 0xFFFFFFFFu, OTA_APP_BASE, OTA_APP_MAX_SIZE));   /* erased flash */
    CHECK(!boot_vectors_ok(0x20020000u, 0x08008100u, OTA_APP_BASE, OTA_APP_MAX_SIZE));  /* not Thumb */
}

/* ------------------------------------------------------- rollback tests */
#define OLD_SIZE 3000u
static uint8_t g_old[OLD_SIZE];

static void put_old_app(void)
{
    uint32_t i, sp = 0x20002000u, rst = OTA_APP_BASE + 0x201u;
    for (i = 0; i < OLD_SIZE; i++) g_old[i] = (uint8_t)(i * 13u + 1u);
    memcpy(&g_old[0], &sp, 4);
    memcpy(&g_old[4], &rst, 4);
    g_old[OLD_SIZE - 1u] = 0x42u;                         /* last byte not 0xFF: size is exact */
    memset(f_int, 0xFF, sizeof f_int);
    memcpy(f_int, g_old, OLD_SIZE);
}

/* Download version ver of g_img through the OTA module; header ends READY. */
static void download(const char *ver)
{
    char cks[12];
    snprintf(cks, sizeof cks, "%08lx", (unsigned long)crc32_calc(g_img, IMG_SIZE));
    ota_init(); f_log[0] = '\0'; f_chunk_req = false;
    attrs(OTA_TITLE, ver, IMG_SIZE, cks, "CRC32");
    serve_chunks(20);
}

/* Pretend the installed image is the version we are running (keeps state and boots). */
static void header_is_current_version(void)
{
    ota_hdr_t h;
    uint8_t st, boots;
    memcpy(&h, f_ota_flash, sizeof h);
    st = h.state; boots = h.boots;
    memset(h.version, 0, sizeof h.version);
    strcpy(h.version, APP_FW_VERSION);
    h.hdr_crc = crc32_calc(&h, OTA_HDR_CRC_LEN);
    h.state = st; h.boots = boots;
    memset(f_ota_flash, 0xFF, FL_SECTOR_SIZE);
    memcpy(f_ota_flash, &h, sizeof h);
}

static void test_rollback(void)
{
    ota_bak_t b;
    uint32_t old_crc, new_crc;
    int reboots;

    make_image();
    put_old_app();
    old_crc = crc32_calc(g_old, OLD_SIZE);
    new_crc = crc32_calc(g_img, IMG_SIZE);
    f_net = NET_CONNECTED;

    /* install backs up the running application first */
    fake_flash_erase_all();
    put_old_app();
    download("0.7.0");
    CHECK(ota_state_byte() == OTA_ST_READY);
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    memcpy(&b, f_bak_flash, sizeof b);
    CHECK(b.magic == OTA_BAK_MAGIC && b.size == OLD_SIZE && b.crc == old_crc && b.for_crc == new_crc);
    CHECK(memcmp(&f_bak_flash[FL_SECTOR_SIZE], g_old, OLD_SIZE) == 0);
    CHECK(memcmp(f_int, g_img, IMG_SIZE) == 0);

    /* new firmware keeps restarting without confirming: rollback on the 3rd restart */
    CHECK(boot_check_and_install(&k_boot) == BOOT_TRIAL);
    CHECK(f_ota_flash[OTA_BOOTS_OFFSET] == 0xFEu);
    CHECK(boot_check_and_install(&k_boot) == BOOT_TRIAL);
    CHECK(boot_check_and_install(&k_boot) == BOOT_ROLLED_BACK);
    CHECK(memcmp(f_int, g_old, OLD_SIZE) == 0);
    CHECK(ota_state_byte() == OTA_ST_ROLLED_BACK);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);

    /* the restored (old) firmware reports the rollback once and refuses that version */
    ota_init(); f_log[0] = '\0'; f_chunk_req = false;
    ota_on_connect();
    CHECK(strstr(f_log, "rolled back: 0.7.0") != NULL);
    CHECK(ota_state_byte() == OTA_ST_RB_REPORTED);
    f_log[0] = '\0';
    {
        char cks[12];
        snprintf(cks, sizeof cks, "%08lx", (unsigned long)new_crc);
        attrs(OTA_TITLE, "0.7.0", IMG_SIZE, cks, "CRC32");
        CHECK(!ota_busy() && !f_chunk_req);              /* not downloaded again */
        ota_init(); f_log[0] = '\0';
        ota_on_connect();
        CHECK(strstr(f_log, "rolled back") == NULL);      /* reported only once */
        attrs(OTA_TITLE, "0.8.0", IMG_SIZE, cks, "CRC32");
        CHECK(ota_busy() && f_chunk_req);                 /* a newer version is accepted */
    }

    /* power loss during install: the backup is not overwritten by the half-written app */
    fake_flash_erase_all();
    put_old_app();
    download("0.9.0");
    f_int_fail = true;
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALL_FAILED);
    f_int_fail = false;
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    memcpy(&b, f_bak_flash, sizeof b);
    CHECK(b.crc == old_crc && memcmp(&f_bak_flash[FL_SECTOR_SIZE], g_old, OLD_SIZE) == 0);
    (void)boot_check_and_install(&k_boot);
    (void)boot_check_and_install(&k_boot);
    CHECK(boot_check_and_install(&k_boot) == BOOT_ROLLED_BACK);
    CHECK(memcmp(f_int, g_old, OLD_SIZE) == 0);

    /* new firmware reaches the server: confirmed, no rollback afterwards */
    fake_flash_erase_all();
    put_old_app();
    download("1.0.0");
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    CHECK(boot_check_and_install(&k_boot) == BOOT_TRIAL);       /* one restart */
    header_is_current_version();
    ota_init(); f_log[0] = '\0';
    ota_on_connect();
    CHECK(ota_state_byte() == OTA_ST_CONFIRMED);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);
    CHECK(memcmp(f_int, g_img, IMG_SIZE) == 0);                 /* new firmware stays */

    /* trial without server for 15 minutes: the app restarts itself */
    fake_flash_erase_all();
    put_old_app();
    download("1.1.0");
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    header_is_current_version();
    f_net = NET_LINK_UP;
    f_now = 100000;
    ota_init();
    reboots = f_reboots;
    ota_poll(f_now + OTA_TRIAL_TIMEOUT_MS - 1000u);
    CHECK(f_reboots == reboots);
    ota_poll(f_now + OTA_TRIAL_TIMEOUT_MS);
    CHECK(f_reboots == reboots + 1);
    f_net = NET_CONNECTED;

    /* backup copy silently corrupted: no backup header, so no rollback to a bad copy */
    fake_flash_erase_all();
    put_old_app();
    download("1.1.5");
    f_bak_silent_fault = true;
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    f_bak_silent_fault = false;
    CHECK(f_bak_flash[0] == 0xFFu);                             /* backup not recorded */
    (void)boot_check_and_install(&k_boot);
    (void)boot_check_and_install(&k_boot);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);     /* nothing to roll back to */
    CHECK(memcmp(f_int, g_img, IMG_SIZE) == 0);

    /* update on trial, then other firmware loaded by cable: the trial is cancelled,
       the bootloader must not restore the old backup over the cable firmware */
    fake_flash_erase_all();
    put_old_app();
    download("1.1.7");
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    ota_init();                                   /* runs APP_FW_VERSION, not 1.1.7 */
    CHECK(ota_state_byte() == OTA_ST_CONFIRMED);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);     /* no rollback */

    /* no previous application to back up: after the trial it simply stays */
    fake_flash_erase_all();
    memset(f_int, 0xFF, sizeof f_int);
    download("1.2.0");
    CHECK(boot_check_and_install(&k_boot) == BOOT_INSTALLED);
    CHECK(f_bak_flash[0] == 0xFFu);                             /* no backup made */
    (void)boot_check_and_install(&k_boot);
    (void)boot_check_and_install(&k_boot);
    CHECK(boot_check_and_install(&k_boot) == BOOT_NOTHING);
    CHECK(ota_state_byte() == OTA_ST_CONFIRMED && memcmp(f_int, g_img, IMG_SIZE) == 0);
}

static void test_app_flow(void)
{
    app_status_t st;

    fake_flash_erase_all();
    f_now = 1000; f_channels = 0; f_net = NET_DOWN; f_unix = 0;
    f_publish_count = 0; f_attr_count = 0;
    app_init();
    run_ms(1000);
    app_get_status(&st);
    CHECK(st.queued == 0 && f_publish_count == 0);

    /* fire while offline: queued, not lost */
    f_channels = 0x001;
    run_ms(300);
    app_get_status(&st);
    CHECK(st.channels == 0x001);
    CHECK(st.queued == 1u);
    CHECK(f_publish_count == 0);
    f_channels = 0;
    run_ms(300);
    app_get_status(&st);
    CHECK(st.queued == 2u);

    /* power loss while offline: both events survive the reboot */
    app_init();
    run_ms(100);
    app_get_status(&st);
    CHECK(st.queued == 2u);

    /* server comes back: attributes, queued events in order, then heartbeat */
    f_net = NET_CONNECTED;
    run_ms(20);
    app_get_status(&st);
    CHECK(f_attr_count == 1);
    CHECK(st.queued == 0u);
    CHECK(st.sent == 3u);                          /* 2 queued + 1 heartbeat */
    CHECK(strstr(f_last_payload, "\"fire\":0") != NULL);
    CHECK(f_leds[BIO_LED_SERVER]);

    /* heartbeat every 30 s */
    f_publish_count = 0;
    run_ms(APP_HEARTBEAT_MS + 50u);
    CHECK(f_publish_count == 1);

    /* with valid time the event carries a timestamp */
    bio_set_unix_ms(1763290000000ull);
    f_channels = 0x002;
    run_ms(300);
    CHECK(strncmp(f_last_payload, "{\"ts\":17632900", 14) == 0);
    CHECK(strstr(f_last_payload, "\"fault\":1") != NULL);
    CHECK(strcmp(f_last_topic, APP_TOPIC_TELEMETRY) == 0);

    /* ERROR LED after 5 minutes without server */
    f_net = NET_LINK_UP;
    run_ms(APP_NET_LOST_ERROR_MS + 100u);
    CHECK(f_leds[BIO_LED_ERROR]);
    CHECK(!f_leds[BIO_LED_SERVER]);
}

int main(void)
{
    test_debounce();
    test_queue();
    test_json();
    test_elog();
    test_config();
    test_web();
    test_ota();
    test_rollback();
    test_app_flow();
    printf("tests: %d passed, %d failed\n", g_test_pass, g_test_fail);
    g_test_done = 1;
    return g_test_fail != 0;
}
