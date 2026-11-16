#include "boot_core.h"
#include "crc32.h"
#include "ota_layout.h"

#define BLK 256u

/* CRC-32 computed in blocks (same result as crc32_calc over the whole range). */
static bool crc_range(bool (*rd)(uint32_t, void *, uint32_t), void (*kick)(void),
                      uint32_t addr, uint32_t len, uint32_t *out)
{
    static uint8_t b[BLK];
    uint32_t c = 0xFFFFFFFFu, off = 0;

    while (off < len) {
        uint32_t n = (len - off) > BLK ? BLK : (len - off), i;
        if (!rd(addr + off, b, n)) return false;
        for (i = 0; i < n; i++) {
            unsigned k;
            c ^= b[i];
            for (k = 0; k < 8u; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
        off += n;
        if ((off & 0x3FFFu) == 0u) kick();
    }
    *out = ~c;
    return true;
}

bool boot_vectors_ok(uint32_t sp, uint32_t reset, uint32_t app_base, uint32_t app_max)
{
    return sp > OTA_RAM_START && sp <= OTA_RAM_END && (sp & 3u) == 0u
        && (reset & 1u) == 1u && reset > app_base && reset < app_base + app_max;
}

static void set_state(const boot_ops_t *o, uint8_t st)
{
    (void)o->ext_program(OTA_EXT_HDR + OTA_STATE_OFFSET, &st, 1);
}

static bool copy_and_verify(const boot_ops_t *o, uint32_t size, uint32_t crc)
{
    static uint8_t b[BLK];
    uint32_t off, c;

    if (!o->int_erase(o->app_base, size)) return false;
    o->kick();
    for (off = 0; off < size; off += BLK) {
        uint32_t n = (size - off) > BLK ? BLK : (size - off);
        if (!o->ext_read(OTA_EXT_IMAGE + off, b, n)) return false;
        if (!o->int_program(o->app_base + off, b, n)) return false;
        if ((off & 0x3FFFu) == 0u) o->kick();
    }
    return crc_range(o->int_read, o->kick, o->app_base, size, &c) && c == crc;
}

boot_result_t boot_check_and_install(const boot_ops_t *o)
{
    ota_hdr_t h;
    uint32_t crc, vec[2];
    int attempt;

    if (!o->ext_read(OTA_EXT_HDR, &h, sizeof h) || h.magic != OTA_MAGIC
        || h.hdr_crc != crc32_calc(&h, OTA_HDR_CRC_LEN) || h.state != OTA_ST_READY) {
        return BOOT_NOTHING;
    }
    /* image must be complete, fit, and look like an application for this address */
    if (h.size < 8u || h.size > o->app_max
        || !crc_range(o->ext_read, o->kick, OTA_EXT_IMAGE, h.size, &crc) || crc != h.crc
        || !o->ext_read(OTA_EXT_IMAGE, vec, sizeof vec)
        || !boot_vectors_ok(vec[0], vec[1], o->app_base, o->app_max)) {
        set_state(o, OTA_ST_BAD);
        return BOOT_BAD_IMAGE;
    }
    for (attempt = 0; attempt < 2; attempt++) {
        if (copy_and_verify(o, h.size, h.crc)) {
            set_state(o, OTA_ST_INSTALLED);
            return BOOT_INSTALLED;
        }
    }
    return BOOT_INSTALL_FAILED;
}
