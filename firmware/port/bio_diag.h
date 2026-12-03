/*
 * Reset diagnosis: why did the board reset itself?
 *
 * Before a watchdog reset, the cause is kept in RTC backup registers
 * (BKP1R..BKP6R, which survive a reset) and printed on the next boot:
 *   - main loop stuck: the last network step the loop entered (diag stage)
 *   - HardFault: program counter, LR and fault status registers
 * Find the function of a PC in Keil: Listings/FAM-GW.map, or
 * Debug -> Disassembly window -> "Show Code at Address".
 */
#ifndef BIO_DIAG_H
#define BIO_DIAG_H

#include <stdint.h>

typedef enum {
    DIAG_APP = 0,          /* application code, not inside a network step */
    DIAG_NET_LINK,         /* reading the PHY link */
    DIAG_NET_DHCP,         /* DHCP client */
    DIAG_NET_HTTP,         /* web configuration page */
    DIAG_NET_SNTP,         /* time request / reply */
    DIAG_NET_TCP_CONNECT,  /* TCP connection to the MQTT server */
    DIAG_NET_TLS,          /* TLS handshake */
    DIAG_NET_MQTT_CONNECT, /* MQTT CONNECT */
    DIAG_NET_MQTT_YIELD,   /* MQTT receive / keep-alive */
    DIAG_NET_PUBLISH,      /* MQTT publish */
    DIAG_STAGE_COUNT
} diag_stage_t;

/* Record the step the main loop is in (cheap: one variable write). */
void diag_stage(diag_stage_t stage);

/* Called from HardFault_Handler (stm32f4xx_it.c) with the value of LR on entry. */
void diag_hardfault(uint32_t exc_return);

/* Print the saved diagnosis of the last reset, if any, and clear it. */
void diag_report(void);

#endif /* BIO_DIAG_H */
