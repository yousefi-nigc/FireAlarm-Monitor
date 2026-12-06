#include "boot_core.h"
#include "crc32.h"
#include "ota_layout.h"

#define BLK      256u
#define SECTOR   4096u

static uint8_t s_buf[BLK];

typedef bool (*rd_fn)(uint32_t, void *, uint32_t);

/* CRC-32 of a range, read in blocks (same result as crc32_calc). */
static bool crc_range(rd_fn rd, void (*kick)(void), uint32_t addr, uint32_t len, uint32_t *out)
{
    uint32_t c = 0xFFFFFFFFu, off = 0;

    while (off < len) {
        uint32_t n = (len - off) > BLK ? BLK : (len - off), i;
        if (!rd(addr + off, s_buf, n)) return false;
        for (i = 0; i < n; i++) {
            unsigned k;
            c ^= s_buf[i];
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

static bool int_app_ok(const boot_ops_t *o)
{
    uint32_t v[2];
    return o->int_read(o->app_base, v, sizeof v) && boot_vectors_ok(v[0], v[1], o->app_base, o->app_max);
}

static void set_byte(const boot_ops_t *o, uint32_t offset, uint8_t v)
{
    (void)o->ext_program(OTA_EXT_HDR + offset, &v, 1);
}

/* Copy [src, src+size) of the external flash into the internal application area. */
static bool ext_to_int(const boot_ops_t *o, uint32_t src, uint32_t size, uint32_t crc)
{
    uint32_t off, c;

    if (!o->int_erase(o->app_base, size)) return false;
    o->kick();
    for (off = 0; off < size; off += BLK) {
        uint32_t n = (size - off) > BLK ? BLK : (size - off);
        if (!o->ext_read(src + off, s_buf, n) || !o->int_program(o->app_base + off, s_buf, n)) return false;
        if ((off & 0x3FFFu) == 0u) o->kick();
    }
    return crc_range(o->int_read, o->kick, o->app_base, size, &c) && c == crc;
}

/* Size of the application in internal flash: up to the last non-erased byte. */
static uint32_t int_used_size(const boot_ops_t *o)
{
    uint32_t end = o->app_max;

    while (end > 0u) {
        uint32_t n = end >= BLK ? BLK : end, i;
        if (!o->int_read(o->app_base + end - n, s_buf, n)) return 0;
        for (i = n; i > 0u; i--) {
            if (s_buf[i - 1u] != 0xFFu) return end - n + i;
        }
        end -= n;
        if ((end & 0xFFFFu) == 0u) o->kick();
    }
    return 0;
}

static bool read_bak(const boot_ops_t *o, ota_bak_t *b)
{
    return o->ext_read(OTA_EXT_BAK_HDR, b, sizeof *b) && b->magic == OTA_BAK_MAGIC
        && b->hdr_crc == crc32_calc(b, OTA_BAK_CRC_LEN) && b->size >= 8u && b->size <= o->app_max;
}

/* Back up the running application before it is overwritten by update new_crc.
 * Skipped if a backup for this same update already exists (an earlier attempt
 * was interrupted: the internal flash may already be half overwritten). */
static void ensure_backup(const boot_ops_t *o, uint32_t new_crc)
{
    ota_bak_t b;
    uint32_t size, off, crc, src_crc;

    if (read_bak(o, &b) && b.for_crc == new_crc) return;
    (void)o->ext_erase(OTA_EXT_BAK_HDR);                 /* old backup invalid from here */
    if (!int_app_ok(o) || (size = int_used_size(o)) < 8u) return;   /* nothing to keep */
    if (!crc_range(o->int_read, o->kick, o->app_base, size, &src_crc)) return;

    for (off = 0; off < size; off += BLK) {
        uint32_t n = (size - off) > BLK ? BLK : (size - off);
        if ((off % SECTOR) == 0u && !o->ext_erase(OTA_EXT_BACKUP + off)) return;
        if (!o->int_read(o->app_base + off, s_buf, n) || !o->ext_program(OTA_EXT_BACKUP + off, s_buf, n)) return;
        if ((off & 0x3FFFu) == 0u) o->kick();
    }
    /* the copy must match the running application, or there is no backup */
    if (!crc_range(o->ext_read, o->kick, OTA_EXT_BACKUP, size, &crc) || crc != src_crc) return;
    b.magic = OTA_BAK_MAGIC;
    b.size = size;
    b.crc = crc;
    b.for_crc = new_crc;
    b.hdr_crc = crc32_calc(&b, OTA_BAK_CRC_LEN);
    (void)o->ext_program(OTA_EXT_BAK_HDR, &b, sizeof b);
}

static boot_result_t install(const boot_ops_t *o, const ota_hdr_t *h)
{
    uint32_t crc, vec[2];
    int attempt;

    /* image must be complete, fit, and look like an application for this address */
    if (h->size < 8u || h->size > o->app_max
        || !crc_range(o->ext_read, o->kick, OTA_EXT_IMAGE, h->size, &crc) || crc != h->crc
        || !o->ext_read(OTA_EXT_IMAGE, vec, sizeof vec)
        || !boot_vectors_ok(vec[0], vec[1], o->app_base, o->app_max)) {
        set_byte(o, OTA_STATE_OFFSET, OTA_ST_BAD);
        return BOOT_BAD_IMAGE;
    }
    ensure_backup(o, h->crc);
    for (attempt = 0; attempt < 2; attempt++) {
        if (ext_to_int(o, OTA_EXT_IMAGE, h->size, h->crc)) {
            set_byte(o, OTA_STATE_OFFSET, OTA_ST_INSTALLED);
            return BOOT_INSTALLED;
        }
    }
    return BOOT_INSTALL_FAILED;
}

static boot_result_t trial_boot(const boot_ops_t *o, const ota_hdr_t *h)
{
    ota_bak_t b;
    unsigned used = 0;
    uint8_t v = h->boots;

    while (v != 0xFFu && used < 8u) { v = (uint8_t)((v >> 1) | 0x80u); used++; }   /* cleared bits */
    if (used + 1u < OTA_TRIAL_BOOTS) {
        set_byte(o, OTA_BOOTS_OFFSET, (uint8_t)(h->boots << 1));   /* clear one more bit */
        return BOOT_TRIAL;
    }
    /* never confirmed after OTA_TRIAL_BOOTS restarts: restore the previous application */
    if (read_bak(o, &b) && b.for_crc == h->crc) {
        int attempt;
        for (attempt = 0; attempt < 2; attempt++) {
            if (ext_to_int(o, OTA_EXT_BACKUP, b.size, b.crc)) {
                set_byte(o, OTA_STATE_OFFSET, OTA_ST_ROLLED_BACK);
                return BOOT_ROLLED_BACK;
            }
        }
        return BOOT_INSTALL_FAILED;                          /* retried next boot */
    }
    set_byte(o, OTA_STATE_OFFSET, OTA_ST_CONFIRMED);         /* no backup: keep what we have */
    return BOOT_NOTHING;
}

boot_result_t boot_check_and_install(const boot_ops_t *o)
{
    ota_hdr_t h;

    if (!o->ext_read(OTA_EXT_HDR, &h, sizeof h) || h.magic != OTA_MAGIC
        || h.hdr_crc != crc32_calc(&h, OTA_HDR_CRC_LEN)) {
        return BOOT_NOTHING;
    }
    if (h.state == OTA_ST_READY) {
        return install(o, &h);
    }
    if (h.state == OTA_ST_INSTALLED) {
        return trial_boot(o, &h);
    }
    return BOOT_NOTHING;
}
