/*
 * RTC clock fallback: run the RTC on the internal LSI oscillator when the
 * 32.768 kHz crystal (LSE) does not start, instead of stopping in
 * Error_Handler. Needed on STM32F4DISCOVERY boards without crystal X3, and
 * keeps a final board running if its LSE crystal fails.
 *
 * Start-up order (main.c, USER CODE sections):
 *   HAL_Init()
 *   clk_lse_probe()          before SystemClock_Config()
 *   SystemClock_Config()     LSE on or off depending on the probe (see main.h)
 *   clk_measure_lsi()        after SystemClock_Config(): needs the HSE clock
 *   MX_RTC_Init()            RTC on LSE or LSI; prescaler set by clk_rtc_apply()
 */
#ifndef CLOCK_FALLBACK_H
#define CLOCK_FALLBACK_H

#include <stdbool.h>
#include <stdint.h>

#define CLK_LSE_PROBE_MS    2500u    /* LSE start-up is up to about 2 s */

/* Try to start the LSE crystal; leaves it off if it does not become ready. */
bool     clk_lse_probe(uint32_t timeout_ms);

/* true if the LSE crystal is running and clocks the RTC. */
bool     clk_lse_ok(void);

/* Values for the generated clock code (replace RCC_LSE_ON and
 * RCC_RTCCLKSOURCE_LSE through main.h). */
uint32_t clk_lse_state(void);
uint32_t clk_rtc_source(void);

/* Measure the real LSI frequency against the HSE clock (TIM5 channel 4).
 * Returns Hz; keeps the nominal 32000 Hz if the measurement fails. */
uint32_t clk_measure_lsi(void);
uint32_t clk_lsi_hz(void);

/* With LSI: set the RTC prescalers for 1 Hz from the measured frequency.
 * Does nothing with LSE (the generated values are already right). */
bool     clk_rtc_apply(void);

#endif /* CLOCK_FALLBACK_H */
