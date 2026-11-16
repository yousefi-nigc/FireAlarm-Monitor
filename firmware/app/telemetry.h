/*
 * JSON builders for the ThingsBoard messages (docs/04-message-format.md).
 * No heap, no floating point. Each function returns the JSON length,
 * or -1 if the buffer is too small.
 */
#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <stddef.h>
#include <stdint.h>
#include "event_queue.h"

int tm_build_telemetry(char *buf, size_t size, const fam_event_t *e);

int tm_build_attributes(char *buf, size_t size, const char *fw_version,
                        const uint8_t mac[6], const uint8_t ip[4],
                        const char *boot_reason);

/* Convert a raw 12-bit ADC value of the 24 V divider to tenths of a volt. */
uint16_t tm_v24_from_adc(uint16_t raw);

#endif /* TELEMETRY_H */
