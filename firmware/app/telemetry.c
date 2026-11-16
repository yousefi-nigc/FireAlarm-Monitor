#include <stdarg.h>
#include <stdio.h>
#include "telemetry.h"
#include "app_config.h"

static const char *const k_keys[APP_NUM_CHANNELS] = APP_INPUT_KEYS;

/* Append formatted text; keeps track of the position and overflow. */
typedef struct { char *buf; size_t size; size_t len; int err; } sb_t;

static void sb_add(sb_t *sb, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (sb->err) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(sb->buf + sb->len, sb->size - sb->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sb->size - sb->len) {
        sb->err = 1;
        return;
    }
    sb->len += (size_t)n;
}

int tm_build_telemetry(char *buf, size_t size, const fam_event_t *e)
{
    sb_t sb = { buf, size, 0, 0 };
    unsigned i;

    if (size == 0u) {
        return -1;
    }
    buf[0] = '\0';
    if (e->ts_ms != 0u) {
        /* split into two 32-bit halves: printf of 64-bit values is not
           available in every embedded C library */
        unsigned long hi = (unsigned long)(e->ts_ms / 1000000000ull);
        unsigned long lo = (unsigned long)(e->ts_ms % 1000000000ull);
        if (hi != 0u) {
            sb_add(&sb, "{\"ts\":%lu%09lu,\"values\":{", hi, lo);
        } else {
            sb_add(&sb, "{\"ts\":%lu,\"values\":{", lo);
        }
    } else {
        sb_add(&sb, "{");
    }
    for (i = 0; i < APP_NUM_CHANNELS; i++) {
        sb_add(&sb, "\"%s\":%u,", k_keys[i], (unsigned)((e->channels >> i) & 1u));
    }
    sb_add(&sb, "\"v24\":%u.%u}", (unsigned)(e->v24_dv / 10u), (unsigned)(e->v24_dv % 10u));
    if (e->ts_ms != 0u) {
        sb_add(&sb, "}");
    }
    return sb.err ? -1 : (int)sb.len;
}

int tm_build_attributes(char *buf, size_t size, const char *fw_version,
                        const uint8_t mac[6], const uint8_t ip[4],
                        const char *boot_reason)
{
    sb_t sb = { buf, size, 0, 0 };

    if (size == 0u) {
        return -1;
    }
    sb_add(&sb, "{\"fw_version\":\"%s\","
                "\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\","
                "\"ip\":\"%u.%u.%u.%u\",\"boot_reason\":\"%s\"}",
           fw_version, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
           ip[0], ip[1], ip[2], ip[3], boot_reason);
    return sb.err ? -1 : (int)sb.len;
}

uint16_t tm_v24_from_adc(uint16_t raw)
{
    /* V = raw / 4095 * 3.3 V * 110 / 10  -> tenths of a volt, rounded */
    uint32_t mv_in = ((uint32_t)raw * APP_ADC_VREF_MV + APP_ADC_FULL_SCALE / 2u) / APP_ADC_FULL_SCALE;
    uint32_t mv = mv_in * APP_V24_DIV_NUM / APP_V24_DIV_DEN;
    return (uint16_t)((mv + 50u) / 100u);
}
