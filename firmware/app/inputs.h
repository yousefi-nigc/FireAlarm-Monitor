/*
 * Debounce for up to 16 digital channels.
 * A channel changes its stable state only after the raw level has been
 * different from the stable state continuously for debounce_ms.
 */
#ifndef INPUTS_H
#define INPUTS_H

#include <stdint.h>

typedef struct {
    uint16_t stable;          /* debounced state, bit n = channel n active */
    uint16_t pending;         /* channels whose raw level differs from stable */
    uint32_t since[16];       /* time the difference was first seen */
    uint32_t debounce_ms;
    uint8_t  count;
} inputs_t;

void     inputs_init(inputs_t *in, uint8_t count, uint32_t debounce_ms,
                     uint16_t initial_raw);

/* Feed one raw sample. Returns a mask of channels whose stable state changed. */
uint16_t inputs_update(inputs_t *in, uint16_t raw, uint32_t now_ms);

static inline uint16_t inputs_state(const inputs_t *in) { return in->stable; }

#endif /* INPUTS_H */
