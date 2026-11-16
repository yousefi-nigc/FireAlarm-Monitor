/*
 * Persistent store-and-forward log of input events in serial NOR flash.
 *
 * Layout: a ring of fixed 32-byte records over N sectors of 4 KB
 * (128 records per sector). Each record:
 *   [0]     state   0xFF empty, 0xFE written (not yet sent), 0xFC sent
 *   [1]     version
 *   [2..3]  reserved (0xFFFF)
 *   [4..7]  sequence number (increments for every record)
 *   [8..15] timestamp ms since 1970 (0 = unknown)
 *   [16..17] channels, [18..19] v24 in tenths of a volt
 *   [20..23] CRC-32 of bytes 4..19
 *   [24..31] padding (0xFF)
 *
 * Marking a record as sent only clears bits of the state byte, so it needs
 * no erase. A record torn by a power loss fails its CRC and is ignored.
 * When the writer enters a new sector, that sector (holding the oldest
 * records) is erased first; unsent records lost this way are counted as
 * dropped. If the flash chip does not answer, a RAM queue is used instead.
 */
#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <stdbool.h>
#include <stdint.h>
#include "event_queue.h"

#define ELOG_REC_SIZE        32u
#define ELOG_REC_PER_SECTOR  (4096u / ELOG_REC_SIZE)

typedef struct {
    bool     flash_ok;     /* false: RAM fallback in use */
    uint32_t base;         /* first byte address of the region */
    uint32_t nrec;         /* number of record slots */
    uint32_t head;         /* next slot to write */
    uint32_t tail;         /* oldest unsent slot (== head when empty) */
    uint32_t count;        /* unsent records */
    uint32_t seq;          /* sequence number of the next record */
    uint32_t dropped;      /* unsent records lost to wrap-around */
    event_queue_t ram;     /* fallback */
} event_log_t;

/* Mount the log in [base, base + sectors * 4 KB). Scans flash to find the
 * newest record and the oldest unsent one. Returns true if flash is used. */
bool elog_init(event_log_t *lg, uint32_t base, uint32_t sectors);

void     elog_push(event_log_t *lg, const fam_event_t *e);
bool     elog_peek(event_log_t *lg, fam_event_t *out);   /* oldest unsent */
void     elog_pop(event_log_t *lg);                      /* mark it sent */
uint32_t elog_count(const event_log_t *lg);
uint32_t elog_dropped(const event_log_t *lg);

#endif /* EVENT_LOG_H */
