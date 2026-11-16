#include "event_queue.h"

void eq_init(event_queue_t *q)
{
    q->head = 0;
    q->count = 0;
    q->dropped = 0;
}

void eq_push(event_queue_t *q, const fam_event_t *e)
{
    q->buf[q->head] = *e;
    q->head = (uint16_t)((q->head + 1u) % APP_EVENT_QUEUE_LEN);
    if (q->count < APP_EVENT_QUEUE_LEN) {
        q->count++;
    } else {
        q->dropped++;          /* overwrote the oldest entry */
    }
}

bool eq_peek(const event_queue_t *q, fam_event_t *out)
{
    uint16_t tail;

    if (q->count == 0u) {
        return false;
    }
    tail = (uint16_t)((q->head + APP_EVENT_QUEUE_LEN - q->count) % APP_EVENT_QUEUE_LEN);
    *out = q->buf[tail];
    return true;
}

void eq_pop(event_queue_t *q)
{
    if (q->count > 0u) {
        q->count--;
    }
}
