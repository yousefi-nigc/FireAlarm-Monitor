/*
 * Store-and-forward queue of state snapshots.
 * Events are kept while the server is unreachable and sent oldest first.
 * When the queue is full the oldest entry is dropped (and counted).
 * TODO: mirror to the W25Q64 flash so events survive a power loss.
 */
#ifndef EVENT_QUEUE_H
#define EVENT_QUEUE_H

#include <stdbool.h>
#include <stdint.h>
#include "app_config.h"

typedef struct {
    uint64_t ts_ms;        /* 0 = time not valid when recorded */
    uint16_t channels;     /* bit n = channel n active */
    uint16_t v24_dv;       /* 24 V in tenths of a volt */
} fam_event_t;

typedef struct {
    fam_event_t buf[APP_EVENT_QUEUE_LEN];
    uint16_t head;         /* next write position */
    uint16_t count;
    uint32_t dropped;
} event_queue_t;

void eq_init(event_queue_t *q);
void eq_push(event_queue_t *q, const fam_event_t *e);
bool eq_peek(const event_queue_t *q, fam_event_t *out);   /* oldest */
void eq_pop(event_queue_t *q);
static inline uint16_t eq_count(const event_queue_t *q) { return q->count; }

#endif /* EVENT_QUEUE_H */
