#include "inputs.h"

void inputs_init(inputs_t *in, uint8_t count, uint32_t debounce_ms, uint16_t initial_raw)
{
    uint8_t i;
    uint16_t mask = (count >= 16u) ? 0xFFFFu : (uint16_t)((1u << count) - 1u);

    in->count = count;
    in->debounce_ms = debounce_ms;
    in->stable = (uint16_t)(initial_raw & mask);  /* trust the first sample at boot */
    in->pending = 0;
    for (i = 0; i < 16u; i++) {
        in->since[i] = 0;
    }
}

uint16_t inputs_update(inputs_t *in, uint16_t raw, uint32_t now_ms)
{
    uint16_t changed = 0;
    uint8_t i;

    for (i = 0; i < in->count; i++) {
        uint16_t bit = (uint16_t)(1u << i);
        uint16_t differs = (uint16_t)((raw ^ in->stable) & bit);

        if (!differs) {
            in->pending &= (uint16_t)~bit;          /* glitch ended: restart */
            continue;
        }
        if (!(in->pending & bit)) {
            in->pending |= bit;                     /* first sample of a change */
            in->since[i] = now_ms;
            continue;
        }
        if ((uint32_t)(now_ms - in->since[i]) >= in->debounce_ms) {
            in->stable ^= bit;                      /* change confirmed */
            in->pending &= (uint16_t)~bit;
            changed |= bit;
        }
    }
    return changed;
}
