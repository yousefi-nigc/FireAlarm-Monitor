#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ota.h"
#include "app_config.h"
#include "board_io.h"
#include "boot_core.h"
#include "crc32.h"
#include "flash_if.h"
#include "net_if.h"
#include "ota_layout.h"

#define TOPIC_ATTR        "v1/devices/me/attributes"
#define TOPIC_ATTR_REQ    "v1/devices/me/attributes/request/1"
#define TOPIC_ATTR_RESP   "v1/devices/me/attributes/response/+"
#define TOPIC_FW_RESP     "v2/fw/response/+/chunk/+"
#define FW_KEYS           "{\"sharedKeys\":\"fw_title,fw_version,fw_size,fw_checksum,fw_checksum_algorithm\"}"

typedef enum { OTA_IDLE = 0, OTA_DOWNLOADING, OTA_DONE, OTA_FAILED } ota_state_t;

static struct {
    ota_state_t st;
    char     version[16];
    uint32_t size, crc_a, crc_b;          /* checksum in both byte orders (ThingsBoard 3.9 sends it little-endian) */
    uint32_t req_id, chunk, nchunks;
    uint32_t t_req;
    uint8_t  retries;
    bool     report_updated;
    bool     trial;               /* running an unconfirmed new version */
    uint32_t t_boot;
    bool     report_rollback;
    char     blocked[16];         /* version that was rolled back: never retried */
    bool     reboot;
    uint32_t t_reboot;
} o;

static char s_msg[512];

/* ------------------------------------------------------------ small helpers */

static void publish_state(const char *state, const char *error)
{
    char b[160];
    int n = error
        ? snprintf(b, sizeof b, "{\"fw_state\":\"%s\",\"fw_error\":\"%s\"}", state, error)
        : snprintf(b, sizeof b, "{\"fw_state\":\"%s\"}", state);
    if (n > 0) (void)net_publish(APP_TOPIC_TELEMETRY, b, (size_t)n);
}

static void fail(const char *why)
{
    o.st = OTA_FAILED;
    bio_log("OTA failed: %s\r\n", why);
    publish_state("FAILED", why);
}

/* Find "key": in a zero-terminated JSON text; returns the value start. */
static const char *json_val(const char *js, const char *key)
{
    char pat[40];
    const char *p;

    snprintf(pat, sizeof pat, "\"%s\"", key);
    p = strstr(js, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ') p++;
    return p;
}

static bool json_str(const char *js, const char *key, char *out, size_t cap)
{
    const char *v = json_val(js, key);
    size_t n = 0;

    if (!v || *v != '"') return false;
    v++;
    while (*v && *v != '"' && n + 1u < cap) out[n++] = *v++;
    out[n] = '\0';
    return *v == '"';
}

static bool json_uint(const char *js, const char *key, uint32_t *out)
{
    const char *v = json_val(js, key);

    if (!v || *v < '0' || *v > '9') return false;
    *out = (uint32_t)strtoul(v, NULL, 10);
    return true;
}

static bool parse_hex32(const char *s, uint32_t *v)
{
    char *end;

    if (strlen(s) != 8u) return false;
    *v = (uint32_t)strtoul(s, &end, 16);
    return *end == '\0';
}

static uint32_t swap32(uint32_t v)
{
    return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
}

/* ------------------------------------------------------------- download */

static void request_chunk(void)
{
    char topic[48], pl[12];
    int n;

    snprintf(topic, sizeof topic, "v2/fw/request/%lu/chunk/%lu", (unsigned long)o.req_id, (unsigned long)o.chunk);
    n = snprintf(pl, sizeof pl, "%u", OTA_CHUNK_SIZE);
    o.t_req = bio_millis();
    (void)net_publish(topic, pl, (size_t)n);
}

static void finish(void)
{
    static uint8_t b[256];
    static ota_hdr_t h;
    uint32_t off, crc, vec[2];

    /* CRC of what is really in flash */
    crc = 0;
    {
        uint32_t c = 0xFFFFFFFFu;
        for (off = 0; off < o.size; off += sizeof b) {
            uint32_t n = (o.size - off) > sizeof b ? (uint32_t)sizeof b : (o.size - off), i;
            if (!fl_read(OTA_EXT_IMAGE + off, b, n)) { fail("flash read error"); return; }
            for (i = 0; i < n; i++) {
                unsigned k;
                c ^= b[i];
                for (k = 0; k < 8u; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
            }
        }
        crc = ~c;
    }
    publish_state("DOWNLOADED", NULL);
    if (crc != o.crc_a && crc != o.crc_b) { fail("checksum mismatch"); return; }
    if (!fl_read(OTA_EXT_IMAGE, vec, sizeof vec) || !boot_vectors_ok(vec[0], vec[1], OTA_APP_BASE, OTA_APP_MAX_SIZE)) {
        fail("image not linked for 0x08008000");
        return;
    }
    publish_state("VERIFIED", NULL);

    memset(&h, 0xFF, sizeof h);
    h.magic = OTA_MAGIC;
    h.size = o.size;
    h.crc = crc;
    memset(h.version, 0, sizeof h.version);
    strncpy(h.version, o.version, sizeof h.version - 1u);
    h.hdr_crc = crc32_calc(&h, OTA_HDR_CRC_LEN);
    h.state = OTA_ST_READY;
    if (!fl_erase_sector(OTA_EXT_HDR) || !fl_program(OTA_EXT_HDR, &h, sizeof h)) {
        fail("flash write error");
        return;
    }
    o.st = OTA_DONE;
    publish_state("UPDATING", NULL);
    bio_log("OTA %s ready, rebooting into bootloader\r\n", o.version);
    o.reboot = true;
    o.t_reboot = bio_millis();
}

static void on_chunk(uint32_t id, uint32_t n, const uint8_t *p, size_t len)
{
    uint32_t off = n * OTA_CHUNK_SIZE, expect, done;

    if (o.st != OTA_DOWNLOADING || id != o.req_id || n != o.chunk) return;
    expect = (o.size - off) < OTA_CHUNK_SIZE ? (o.size - off) : OTA_CHUNK_SIZE;
    if (len != expect) {                  /* wrong size: ask again, limited */
        if (++o.retries > OTA_CHUNK_RETRIES) { fail("bad chunk size"); return; }
        request_chunk();
        return;
    }
    if ((off % FL_SECTOR_SIZE) == 0u && !fl_erase_sector(OTA_EXT_IMAGE + off)) { fail("flash erase error"); return; }
    for (done = 0; done < len; done += FL_PAGE_SIZE) {
        uint32_t k = (uint32_t)(len - done) > FL_PAGE_SIZE ? FL_PAGE_SIZE : (uint32_t)(len - done);
        if (!fl_program(OTA_EXT_IMAGE + off + done, p + done, k)) { fail("flash write error"); return; }
    }
    o.retries = 0;
    if (++o.chunk % 32u == 0u && o.chunk < o.nchunks) {
        bio_log("OTA %s: %lu of %lu chunks\r\n", o.version, (unsigned long)o.chunk, (unsigned long)o.nchunks);
    }
    if (o.chunk >= o.nchunks) {
        finish();
    } else {
        request_chunk();
    }
}

static void consider_update(const char *js)
{
    char title[24], ver[16], algo[12], cks[16];
    uint32_t size, c;

    algo[0] = '\0';
    if (!json_str(js, "fw_title", title, sizeof title) || !json_str(js, "fw_version", ver, sizeof ver)) return;
    if (strcmp(ver, APP_FW_VERSION) == 0) return;               /* already running it */
    if (o.blocked[0] != '\0' && strcmp(ver, o.blocked) == 0) return;   /* rolled back before */
    if (o.st == OTA_DOWNLOADING && strcmp(ver, o.version) == 0) {
        o.t_req = 0;                                            /* resume after reconnect */
        return;
    }
    if (o.st == OTA_DOWNLOADING || o.st == OTA_DONE) return;
    snprintf(o.version, sizeof o.version, "%s", ver);
    if (strcmp(title, OTA_TITLE) != 0) { fail("wrong firmware title"); return; }
    if (!json_str(js, "fw_checksum_algorithm", algo, sizeof algo) || strcmp(algo, "CRC32") != 0) {
        static char why[48];
        snprintf(why, sizeof why, "use checksum algorithm CRC32 (got %s)", algo[0] ? algo : "none");
        fail(why); return;
    }
    if (!json_str(js, "fw_checksum", cks, sizeof cks) || !parse_hex32(cks, &c)) { fail("bad checksum"); return; }
    if (!json_uint(js, "fw_size", &size) || size < 8u || size > OTA_APP_MAX_SIZE) { fail("bad size"); return; }

    o.size = size;
    o.crc_a = c;
    o.crc_b = swap32(c);
    o.chunk = 0;
    o.nchunks = (size + OTA_CHUNK_SIZE - 1u) / OTA_CHUNK_SIZE;
    o.retries = 0;
    o.req_id++;
    if (!fl_erase_sector(OTA_EXT_HDR)) { fail("flash erase error"); return; }
    o.st = OTA_DOWNLOADING;
    bio_log("OTA %s: %lu bytes, %lu chunks\r\n", o.version, (unsigned long)size, (unsigned long)o.nchunks);
    publish_state("DOWNLOADING", NULL);
    request_chunk();
}

/* ------------------------------------------------------------------- API */

/* Change the header state byte and check that the chip really holds it. */
static bool set_state(uint8_t v)
{
    unsigned t;
    uint8_t rd = 0;

    for (t = 0; t < 3u; t++) {
        (void)fl_program(OTA_EXT_HDR + OTA_STATE_OFFSET, &v, 1);
        if (fl_read(OTA_EXT_HDR + OTA_STATE_OFFSET, &rd, 1) && rd == v) return true;
    }
    bio_log("OTA: state byte not saved (wanted %02X, flash holds %02X)\r\n", v, rd);
    return false;
}

void ota_init(void)
{
    ota_hdr_t h;

    memset(&o, 0, sizeof o);
    if (!fl_read(OTA_EXT_HDR, &h, sizeof h) || h.magic != OTA_MAGIC
        || h.hdr_crc != crc32_calc(&h, OTA_HDR_CRC_LEN)) {
        return;
    }
    h.version[sizeof h.version - 1u] = '\0';
    if (h.state == OTA_ST_INSTALLED && strcmp(h.version, APP_FW_VERSION) == 0) {
        o.report_updated = true;           /* confirmed once the server is reached */
        o.trial = true;
        o.t_boot = bio_millis();
        bio_log("OTA: new firmware on trial, must reach the server\r\n");
    } else if (h.state == OTA_ST_INSTALLED) {
        /* an update was on trial, but different firmware was loaded by cable since:
           end the trial so the bootloader does not restore the old backup over it */
        bio_log("OTA: %s on trial was replaced by cable with %s, trial cancelled\r\n", h.version, APP_FW_VERSION);
        (void)set_state(OTA_ST_CONFIRMED);
    } else if (h.state == OTA_ST_ROLLED_BACK || h.state == OTA_ST_RB_REPORTED) {
        snprintf(o.blocked, sizeof o.blocked, "%s", h.version);
        o.report_rollback = h.state == OTA_ST_ROLLED_BACK;
        bio_log("OTA: version %s was rolled back\r\n", h.version);
    }
}

void ota_on_connect(void)
{
    char b[160];
    int n;

    (void)net_subscribe(TOPIC_ATTR);
    (void)net_subscribe(TOPIC_ATTR_RESP);
    (void)net_subscribe(TOPIC_FW_RESP);
    n = snprintf(b, sizeof b, "{\"current_fw_title\":\"%s\",\"current_fw_version\":\"%s\"%s}",
                 OTA_TITLE, APP_FW_VERSION, o.report_updated ? ",\"fw_state\":\"UPDATED\"" : "");
    if (n > 0 && net_publish(APP_TOPIC_TELEMETRY, b, (size_t)n) && o.report_updated) {
        o.trial = false;                   /* the server was reached: no trial restart */
        if (set_state(OTA_ST_CONFIRMED)) {
            o.report_updated = false;
            bio_log("OTA: running new firmware %s, confirmed\r\n", APP_FW_VERSION);
        } else {
            bio_log("OTA: confirmation of %s not saved, retrying at the next connection\r\n", APP_FW_VERSION);
        }
    }
    if (o.report_rollback) {
        char why[64];
        snprintf(why, sizeof why, "rolled back: %s did not reach the server", o.blocked);
        publish_state("FAILED", why);
        (void)set_state(OTA_ST_RB_REPORTED);
        o.report_rollback = false;
    }
    (void)net_publish(TOPIC_ATTR_REQ, FW_KEYS, sizeof FW_KEYS - 1u);
}

void ota_on_message(const char *topic, size_t tlen, const uint8_t *p, size_t len)
{
    static const char fw[] = "v2/fw/response/";

    if (tlen > sizeof fw - 1u && strncmp(topic, fw, sizeof fw - 1u) == 0) {
        char t[48];
        unsigned long id, n;
        size_t k = tlen < sizeof t - 1u ? tlen : sizeof t - 1u;
        memcpy(t, topic, k);
        t[k] = '\0';
        if (sscanf(t, "v2/fw/response/%lu/chunk/%lu", &id, &n) == 2) {
            on_chunk((uint32_t)id, (uint32_t)n, p, len);
        }
        return;
    }
    if (tlen >= sizeof TOPIC_ATTR - 1u && strncmp(topic, TOPIC_ATTR, sizeof TOPIC_ATTR - 1u) == 0) {
        size_t k = len < sizeof s_msg - 1u ? len : sizeof s_msg - 1u;
        memcpy(s_msg, p, k);
        s_msg[k] = '\0';
        consider_update(s_msg);
    }
}

#if APP_TEST_ROLLBACK
#define TRIAL_MS  (2u * 60u * 1000u)          /* rollback bench test: 2 minutes */
#else
#define TRIAL_MS  OTA_TRIAL_TIMEOUT_MS
#endif

void ota_poll(uint32_t now)
{
    if (o.trial && (uint32_t)(now - o.t_boot) >= TRIAL_MS) {
        /* new firmware cannot reach the server: restart; the bootloader counts
           this and restores the previous version after OTA_TRIAL_BOOTS tries */
        bio_log("OTA: no server during trial, restarting\r\n");
        o.trial = false;
        bio_reboot();
        return;
    }
    if (o.st != OTA_DOWNLOADING || net_state() != NET_CONNECTED) return;   /* wait for the server */
    if (o.t_req == 0u) {                                     /* resume after reconnect */
        request_chunk();
    } else if ((uint32_t)(now - o.t_req) >= OTA_CHUNK_TIMEOUT) {
        if (++o.retries > OTA_CHUNK_RETRIES) {
            fail("chunk timeout");
            return;
        }
        request_chunk();
    }
}

bool ota_busy(void) { return o.st == OTA_DOWNLOADING; }

bool ota_reboot_pending(uint32_t *since_ms)
{
    if (o.reboot && since_ms) *since_ms = o.t_reboot;
    return o.reboot;
}
