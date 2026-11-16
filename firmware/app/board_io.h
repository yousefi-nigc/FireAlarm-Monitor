/*
 * Board I/O interface used by the application layer.
 * The application never calls HAL directly; port/board_io_stm32.c
 * implements these functions on the real board, and test/ fakes them.
 */
#ifndef BOARD_IO_H
#define BOARD_IO_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BIO_LED_RUN = 0,
    BIO_LED_LINK,
    BIO_LED_SERVER,
    BIO_LED_ERROR
} bio_led_t;

/* Milliseconds since boot (wraps after about 49 days; use unsigned math). */
uint32_t bio_millis(void);

/* Raw channel sample: bit n = 1 when channel n is ACTIVE.
 * Bits 0..7 = IN1..IN8 (relay closed), bit 8 = tamper (enclosure open).
 * The port converts the active-low hardware levels. */
uint16_t bio_read_channels(void);

/* true while the factory reset button is pressed. */
bool bio_factory_button(void);

/* Raw 12-bit ADC value of the 24 V sense divider. */
uint16_t bio_read_v24_raw(void);

void bio_led(bio_led_t led, bool on);

/* Report that the main loop is alive. The port refreshes the internal IWDG
 * and the external TPS3823 (WDI edge) from bio_tick_1ms() only while these
 * reports keep coming, so blocking network calls do not cause resets. */
void bio_watchdog_kick(void);

/* Port only: call every 1 ms from the SysTick callback. */
void bio_tick_1ms(void);

/* Wall-clock time in ms since 1970-01-01 UTC, or 0 if not yet valid. */
uint64_t bio_unix_ms(void);
void bio_set_unix_ms(uint64_t unix_ms);

/* Read the unique MAC address from the 24AA02E48 EEPROM. */
bool bio_read_mac(uint8_t mac[6]);

/* Erase stored configuration and reboot (does not return on the board). */
void bio_factory_reset(void);

/* Reason for the last reset, e.g. "power_on", "watchdog", "pin". */
const char *bio_boot_reason(void);

/* printf-style debug output to USART1. */
void bio_log(const char *fmt, ...);

#endif /* BOARD_IO_H */
