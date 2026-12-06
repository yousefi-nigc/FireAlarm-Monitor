#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "config_store.h"
#include "app_config.h"
#include "board_io.h"
#include "crc32.h"
#include "flash_if.h"

#define CFG_MAGIC    0x434D4146u        /* "FAMC" */
#define CFG_VERSION  1u

/* On-flash record: header + payload + CRC, must fit in one 256-byte page. */
typedef struct {
    uint32_t     magic;
    uint32_t     gen;
    uint16_t     len;
    uint16_t     version;
    fam_config_t cfg;
    uint32_t     crc;                    /* over all fields above */
} cfg_rec_t;

typedef char cfg_rec_fits_page[(sizeof(cfg_rec_t) <= FL_PAGE_SIZE) ? 1 : -1];

static uint32_t sector_addr(unsigned s) { return APP_CFG_BASE + s * FL_SECTOR_SIZE; }

static bool read_valid(unsigned s, cfg_rec_t *r)
{
    if (!fl_read(sector_addr(s), r, sizeof *r)) {
        return false;
    }
    return r->magic == CFG_MAGIC && r->version == CFG_VERSION && r->len == sizeof(fam_config_t)
        && r->crc == crc32_calc(r, (uint32_t)offsetof(cfg_rec_t, crc));
}

/* Index of the sector holding the newest valid copy, or -1. */
static int newest(cfg_rec_t *out)
{
    static cfg_rec_t a, b;
    bool va = read_valid(0, &a), vb = read_valid(1, &b);

    if (va && (!vb || a.gen >= b.gen)) { *out = a; return 0; }
    if (vb)                            { *out = b; return 1; }
    return -1;
}

void cfg_defaults(fam_config_t *c, const uint8_t mac[6])
{
    static const uint8_t srv[4] = APP_DEFAULT_SERVER_IP, ntp[4] = APP_DEFAULT_NTP_IP;

    memset(c, 0, sizeof *c);
    snprintf(c->client_id, sizeof c->client_id, "%s", APP_DEFAULT_CLIENT_ID);
    snprintf(c->token, sizeof c->token, "%s", APP_DEFAULT_TOKEN);
    snprintf(c->admin_pass, sizeof c->admin_pass, "FAM-%02X%02X%02X", mac[3], mac[4], mac[5]);
    memcpy(c->server_ip, srv, 4);
    memcpy(c->ntp_ip, ntp, 4);
    c->server_port = APP_DEFAULT_SERVER_PORT;
    c->use_dhcp = APP_USE_DHCP ? 1u : 0u;
    c->use_tls = APP_DEFAULT_USE_TLS ? 1u : 0u;
    c->mask[0] = c->mask[1] = c->mask[2] = 255u;
}

bool cfg_load(fam_config_t *c, const uint8_t mac[6])
{
    static cfg_rec_t r;

    if (newest(&r) < 0) {
        cfg_defaults(c, mac);
        return false;
    }
    *c = r.cfg;
    /* never trust strings from flash to be terminated */
    c->client_id[CFG_ID_LEN - 1u] = '\0';
    c->token[CFG_TOKEN_LEN - 1u] = '\0';
    c->admin_pass[CFG_PASS_LEN - 1u] = '\0';
    return true;
}

bool cfg_save(const fam_config_t *c)
{
    static cfg_rec_t r, cur;
    int s = newest(&cur);
    unsigned target = (s == 0) ? 1u : 0u;

    memset(&r, 0xFF, sizeof r);
    r.magic = CFG_MAGIC;
    r.gen = (s < 0) ? 1u : cur.gen + 1u;
    r.len = sizeof(fam_config_t);
    r.version = CFG_VERSION;
    r.cfg = *c;
    r.crc = crc32_calc(&r, (uint32_t)offsetof(cfg_rec_t, crc));
    if (!fl_erase_sector(sector_addr(target)) || !fl_program(sector_addr(target), &r, sizeof r)) {
        return false;
    }
    if (!read_valid(target, &cur)) {     /* read back */
        const uint8_t *a = (const uint8_t *)&r, *b = (const uint8_t *)&cur;
        unsigned i, diff = 0, first = 0;
        for (i = 0; i < sizeof r; i++) {
            if (a[i] != b[i]) { if (diff++ == 0) first = i; }
        }
        bio_log("settings: read-back differs in %u of %u bytes (first at %u: wrote %02X, read %02X)\r\n",
                diff, (unsigned)sizeof r, first, a[first], b[first]);
        return false;
    }
    return true;
}

void cfg_erase(void)
{
    (void)fl_erase_sector(sector_addr(0));
    (void)fl_erase_sector(sector_addr(1));
}
