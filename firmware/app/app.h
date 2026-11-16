/*
 * FAM-GW application: reads the fire panel inputs, keeps the event queue
 * and talks to the server through net_if.h.
 *
 * Integration (after STM32CubeMX code generation):
 *   app_init();               once, after all MX_xxx_Init() calls
 *   while (1) { app_poll(); } in main(), or in a FreeRTOS task loop
 *   net_tick_1ms();           from HAL_SYSTICK_Callback / HAL_IncTick
 */
#ifndef APP_H
#define APP_H

#include <stdint.h>
#include "net_if.h"

void app_init(void);
void app_poll(void);

/* Status for tests and diagnostics */
typedef struct {
    uint16_t channels;       /* debounced state */
    uint16_t v24_dv;
    uint16_t queued;
    uint32_t dropped;
    uint32_t sent;
} app_status_t;

void app_get_status(app_status_t *st);

/* Network configuration in use (defaults from app_config.h). */
const net_config_t *app_net_config(void);

#endif /* APP_H */
