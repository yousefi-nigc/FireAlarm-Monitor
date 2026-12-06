#include <string.h>
#include "ca_store.h"
#include "app_config.h"
#include "crc32.h"
#include "flash_if.h"

/*
 * Sector layout: header in the first page, PEM text from the second page on.
 * The header is written last, so a write cut short leaves no valid record.
 */
#define CA_MAGIC     0x41434D46u        /* "FMCA" */
#define CA_DATA_OFF  FL_PAGE_SIZE

typedef struct {
    uint32_t magic;
    uint32_t len;
    uint32_t crc;                       /* over the PEM text */
} ca_hdr_t;

typedef char ca_fits_sector[(CA_DATA_OFF + CA_PEM_MAX <= FL_SECTOR_SIZE) ? 1 : -1];

bool ca_store_load(char *pem, size_t cap, size_t *len)
{
    ca_hdr_t h;

    if (!fl_read(APP_CA_BASE, &h, sizeof h) || h.magic != CA_MAGIC || h.len == 0u
        || h.len > CA_PEM_MAX || h.len + 1u > cap) {
        return false;
    }
    if (!fl_read(APP_CA_BASE + CA_DATA_OFF, pem, h.len)) {
        return false;
    }
    if (crc32_calc(pem, h.len) != h.crc) {
        return false;
    }
    pem[h.len] = '\0';
    if (len) {
        *len = h.len;
    }
    return true;
}

bool ca_store_save(const char *pem, size_t len)
{
    ca_hdr_t h;
    size_t off = 0;

    if (len == 0u || len > CA_PEM_MAX) {
        return false;
    }
    if (!fl_erase_sector(APP_CA_BASE)) {
        return false;
    }
    while (off < len) {
        size_t n = len - off;
        if (n > FL_PAGE_SIZE) {
            n = FL_PAGE_SIZE;
        }
        if (!fl_program(APP_CA_BASE + CA_DATA_OFF + off, pem + off, (uint32_t)n)) {
            return false;
        }
        off += n;
    }
    h.magic = CA_MAGIC;
    h.len = (uint32_t)len;
    h.crc = crc32_calc(pem, (uint32_t)len);
    if (!fl_program(APP_CA_BASE, &h, sizeof h)) {
        return false;
    }
    {   /* read back */
        static char chk[CA_PEM_MAX + 1u];
        size_t l2 = 0;
        return ca_store_load(chk, sizeof chk, &l2) && l2 == len && memcmp(chk, pem, len) == 0;
    }
}

void ca_store_erase(void)
{
    (void)fl_erase_sector(APP_CA_BASE);
}
