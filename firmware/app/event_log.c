#include <string.h>
#include "event_log.h"
#include "flash_if.h"

#define ST_EMPTY    0xFFu
#define ST_WRITTEN  0xFEu
#define ST_SENT     0xFCu
#define REC_VERSION 1u

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        unsigned k;
        c ^= *p++;
        for (k = 0; k < 8u; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint32_t rec_addr(const event_log_t *lg, uint32_t i) { return lg->base + i * ELOG_REC_SIZE; }
static uint32_t next(const event_log_t *lg, uint32_t i) { return (i + 1u) % lg->nrec; }

/* Read slot i. Returns its state if the record is complete and its CRC is
 * good, ST_EMPTY if the slot is fully erased, or 0 for anything else. */
static uint8_t read_rec(const event_log_t *lg, uint32_t i, uint8_t r[ELOG_REC_SIZE])
{
    unsigned k;

    if (!fl_read(rec_addr(lg, i), r, ELOG_REC_SIZE)) {
        return 0;
    }
    if (r[0] == ST_EMPTY) {
        for (k = 1; k < ELOG_REC_SIZE; k++) {
            if (r[k] != 0xFFu) {
                return 0;               /* torn write: not usable as empty */
            }
        }
        return ST_EMPTY;
    }
    if ((r[0] != ST_WRITTEN && r[0] != ST_SENT) || r[1] != REC_VERSION) {
        return 0;
    }
    if (crc32(&r[4], 16) != get32(&r[20])) {
        return 0;
    }
    return r[0];
}

/* Move tail forward to the oldest unsent record, or to head if none. */
static void advance_tail(event_log_t *lg)
{
    uint8_t r[ELOG_REC_SIZE];

    while (lg->tail != lg->head) {
        if (read_rec(lg, lg->tail, r) == ST_WRITTEN) {
            return;
        }
        lg->tail = next(lg, lg->tail);
    }
    lg->count = 0;
}

/* Make sure slot head can be programmed: erase its sector when the writer
 * enters it, and skip slots damaged by a power loss. */
static void prepare_head(event_log_t *lg)
{
    uint8_t r[ELOG_REC_SIZE];
    uint32_t guard;

    for (guard = 0; guard < lg->nrec; guard++) {
        if ((lg->head % ELOG_REC_PER_SECTOR) == 0u) {
            uint32_t first = lg->head, i, lost = 0;
            bool tail_here = false;
            for (i = first; i < first + ELOG_REC_PER_SECTOR; i++) {
                if (read_rec(lg, i, r) == ST_WRITTEN) {
                    lost++;
                }
                if (i == lg->tail && lg->count != 0u) {
                    tail_here = true;
                }
            }
            (void)fl_erase_sector(rec_addr(lg, first));
            lg->dropped += lost;
            lg->count = (lg->count > lost) ? lg->count - lost : 0u;
            if (tail_here || lg->count == 0u) {
                lg->tail = (first + ELOG_REC_PER_SECTOR) % lg->nrec;
                if (lg->count == 0u) {
                    lg->tail = lg->head;
                } else {
                    advance_tail(lg);
                }
            }
            return;
        }
        if (read_rec(lg, lg->head, r) == ST_EMPTY) {
            return;
        }
        lg->head = next(lg, lg->head);     /* damaged slot: skip it */
    }
}

bool elog_init(event_log_t *lg, uint32_t base, uint32_t sectors)
{
    uint8_t r[ELOG_REC_SIZE];
    uint32_t size = 0, i, max_seq = 0, min_unsent = 0;
    bool any = false, any_unsent = false;

    memset(lg, 0, sizeof *lg);
    eq_init(&lg->ram);
    if (!fl_init(&size) || size <= base) {
        return false;
    }
    if (base + sectors * FL_SECTOR_SIZE > size) {
        sectors = (size - base) / FL_SECTOR_SIZE;
    }
    if (sectors < 2u) {
        return false;
    }
    lg->flash_ok = true;
    lg->base = base;
    lg->nrec = sectors * ELOG_REC_PER_SECTOR;

    for (i = 0; i < lg->nrec; i++) {
        uint8_t st = read_rec(lg, i, r);
        uint32_t seq;
        if (st != ST_WRITTEN && st != ST_SENT) {
            continue;
        }
        seq = get32(&r[4]);
        if (!any || seq > max_seq) {
            max_seq = seq;
            lg->head = next(lg, i);
            any = true;
        }
        if (st == ST_WRITTEN) {
            lg->count++;
            if (!any_unsent || seq < min_unsent) {
                min_unsent = seq;
                lg->tail = i;
                any_unsent = true;
            }
        }
    }
    lg->seq = any ? max_seq + 1u : 0u;
    if (!any_unsent) {
        lg->tail = lg->head;
    }
    return true;
}

void elog_push(event_log_t *lg, const fam_event_t *e)
{
    uint8_t r[ELOG_REC_SIZE];

    if (!lg->flash_ok) {
        eq_push(&lg->ram, e);
        return;
    }
    prepare_head(lg);
    memset(r, 0xFF, sizeof r);
    r[0] = ST_WRITTEN;
    r[1] = REC_VERSION;
    put32(&r[4], lg->seq);
    put32(&r[8], (uint32_t)e->ts_ms);
    put32(&r[12], (uint32_t)(e->ts_ms >> 32));
    put16(&r[16], e->channels);
    put16(&r[18], e->v24_dv);
    put32(&r[20], crc32(&r[4], 16));
    if (!fl_program(rec_addr(lg, lg->head), r, ELOG_REC_SIZE)) {
        eq_push(&lg->ram, e);          /* keep it in RAM rather than lose it */
        return;
    }
    if (lg->count == 0u) {
        lg->tail = lg->head;
    }
    lg->head = next(lg, lg->head);
    lg->seq++;
    lg->count++;
}

bool elog_peek(event_log_t *lg, fam_event_t *out)
{
    uint8_t r[ELOG_REC_SIZE];

    if (eq_peek(&lg->ram, out)) {      /* RAM entries first (fallback or write errors) */
        return true;
    }
    if (!lg->flash_ok || lg->count == 0u) {
        return false;
    }
    if (read_rec(lg, lg->tail, r) != ST_WRITTEN) {
        advance_tail(lg);
        if (lg->tail == lg->head || read_rec(lg, lg->tail, r) != ST_WRITTEN) {
            lg->count = 0;
            return false;
        }
    }
    out->ts_ms = (uint64_t)get32(&r[8]) | ((uint64_t)get32(&r[12]) << 32);
    out->channels = get16(&r[16]);
    out->v24_dv = get16(&r[18]);
    return true;
}

void elog_pop(event_log_t *lg)
{
    static const uint8_t sent = ST_SENT;

    if (eq_count(&lg->ram) != 0u) {
        eq_pop(&lg->ram);
        return;
    }
    if (!lg->flash_ok || lg->count == 0u) {
        return;
    }
    (void)fl_program(rec_addr(lg, lg->tail), &sent, 1);
    lg->count--;
    lg->tail = next(lg, lg->tail);
    if (lg->count == 0u) {
        lg->tail = lg->head;
    } else {
        advance_tail(lg);
    }
}

uint32_t elog_count(const event_log_t *lg) { return lg->count + eq_count(&lg->ram); }
uint32_t elog_dropped(const event_log_t *lg) { return lg->dropped + lg->ram.dropped; }
