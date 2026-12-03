/*
 * Hardware self-test (see selftest.h).
 *
 * Tests: system clock, HSE and LSE crystals, RTC running, LEDs, MAC EEPROM,
 * W25Q64 (size + write/read in a scratch sector), W5500 (chip version + link),
 * 24 V measurement, inputs. Then a live view; holding the button 5 s in the
 * live view stops the watchdog refresh to prove the board resets.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "main.h"
#include "app_config.h"
#include "board_io.h"
#include "config_store.h"
#include "flash_if.h"
#include "net_if.h"
#include "net_w5500_hw.h"
#include "selftest.h"
#include "telemetry.h"

#define SCRATCH_ADDR   0x7FF000u      /* last 4 KB sector of the 8 MB flash, unused */

extern RTC_HandleTypeDef hrtc;

static int s_fail;

static void wait_ms(uint32_t ms)
{
    uint32_t t0 = HAL_GetTick();
    while ((uint32_t)(HAL_GetTick() - t0) < ms) {
        bio_watchdog_kick();
    }
}

static void result(const char *name, bool ok, const char *fmt, ...)
{
    char detail[64] = "";
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    bio_log("  [%s] %-26s %s\r\n", ok ? "PASS" : "FAIL", name, detail);
    if (!ok) s_fail++;
    bio_watchdog_kick();
}

static uint16_t v24_dv(void)
{
    uint32_t acc = 0;
    unsigned i;
    for (i = 0; i < 16u; i++) acc += bio_read_v24_raw();
    return tm_v24_from_adc((uint16_t)(acc / 16u));
}

static void print_inputs(uint16_t ch)
{
    static const char *const names[APP_NUM_CHANNELS] = APP_INPUT_KEYS;
    unsigned i;

    bio_log("  inputs:");
    for (i = 0; i < APP_NUM_CHANNELS; i++) {
        bio_log(" %s=%u", names[i], (unsigned)((ch >> i) & 1u));
    }
    bio_log("\r\n");
}

bool selftest_requested(void)
{
    if (!bio_factory_button()) return false;
    wait_ms(1000);
    return bio_factory_button();
}

void selftest_run(void)
{
    static uint8_t buf[256], rd[256];
    static fam_config_t cfg;
    static net_config_t nc;
    uint8_t mac[6];
    uint32_t size = 0, i;
    bool ok;
    RTC_TimeTypeDef t1, t2;
    RTC_DateTypeDef d;

    s_fail = 0;
    bio_log("\r\n==== FAM-GW hardware self-test, firmware %s ====\r\n", APP_FW_VERSION);
    bio_log("  boot reason: %s\r\n", bio_boot_reason());

    /* clocks */
    result("System clock 168 MHz", SystemCoreClock == 168000000u, "%lu Hz", (unsigned long)SystemCoreClock);
    result("HSE crystal (8 MHz)", (RCC->CR & RCC_CR_HSERDY) != 0u, "");
    result("LSE crystal (32.768 kHz)", clk_lse_ok(), "%s",
           clk_lse_ok() ? "" : "not running (X3 not fitted on Discovery?)");
    if (!clk_lse_ok()) {
        bio_log("  [INFO] RTC runs on internal LSI     %lu Hz measured\r\n", (unsigned long)clk_lsi_hz());
    }
    HAL_RTC_GetTime(&hrtc, &t1, RTC_FORMAT_BIN); HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN);
    wait_ms(1100);
    HAL_RTC_GetTime(&hrtc, &t2, RTC_FORMAT_BIN); HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN);
    result("RTC running", t1.Seconds != t2.Seconds, "%02u -> %02u s", t1.Seconds, t2.Seconds);

    /* LEDs: chase twice, check by eye */
    for (i = 0; i < 8u; i++) {
        bio_led((bio_led_t)(i % 4u), true);
        wait_ms(150);
        bio_led((bio_led_t)(i % 4u), false);
    }
    result("LEDs RUN/LINK/SERVER/ERROR", true, "check by eye: each lit in turn");

    /* MAC EEPROM */
    ok = bio_read_mac(mac);
    ok = ok && !(mac[0] == 0xFF && mac[1] == 0xFF) && !(mac[0] == 0 && mac[1] == 0 && mac[2] == 0);
    result("MAC EEPROM 24AA02E48", ok, "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    if (!ok) {
        static const uint8_t fb[6] = { 0x02, 0x46, 0x41, 0x4D, 0x00, 0x01 };
        memcpy(mac, fb, 6);
    }

    /* external flash */
    ok = fl_init(&size);
    result("W25Q64 detected", ok && size == 8u * 1024u * 1024u, "%lu bytes", (unsigned long)size);
    if (ok) {
        for (i = 0; i < sizeof buf; i++) buf[i] = (uint8_t)(i ^ 0xA5u);
        ok = fl_erase_sector(SCRATCH_ADDR) && fl_program(SCRATCH_ADDR, buf, sizeof buf)
          && fl_read(SCRATCH_ADDR, rd, sizeof rd) && memcmp(buf, rd, sizeof buf) == 0;
        ok = ok && fl_erase_sector(SCRATCH_ADDR) && fl_read(SCRATCH_ADDR, rd, sizeof rd) && rd[0] == 0xFFu && rd[255] == 0xFFu;
        result("W25Q64 erase/write/read", ok, "scratch sector 0x%06lX", (unsigned long)SCRATCH_ADDR);
    }

    /* W5500 */
    cfg_defaults(&cfg, mac);
    memset(&nc, 0, sizeof nc);
    nc.use_dhcp = true;
    nc.client_id = cfg.client_id;
    nc.token = cfg.token;
    memcpy(nc.server_ip, cfg.server_ip, 4);
    nc.server_port = cfg.server_port;
    net_init(&nc, mac);
    result("W5500 chip", net_hw_version() == 0x04u, "VERSIONR = 0x%02X (expect 0x04)", net_hw_version());
    for (i = 0; i < 30u && !net_hw_link(); i++) wait_ms(100);   /* auto-negotiation takes up to 3 s */
    result("Ethernet link", net_hw_link(), "%s", net_hw_link() ? "cable connected" : "no link: is the cable connected?");

    /* 24 V */
    {
        uint16_t v = v24_dv();
        result("24 V supply (18-30 V)", v >= 180u && v <= 300u, "%u.%u V", v / 10u, v % 10u);
    }

    /* inputs */
    {
        uint16_t ch = bio_read_channels();
        result("Inputs read", true, "0x%03X (all 0 expected with nothing connected)", ch);
        print_inputs(ch);
    }

    bio_log("==== %s: %d test(s) failed ====\r\n", s_fail ? "FAILED" : "ALL PASSED", s_fail);
    bio_log("Live view: inputs and link changes are printed. Hold the button 5 s for the watchdog test.\r\n");

    /* live view */
    {
        uint16_t last = 0xFFFFu;
        bool last_link = !net_hw_link();
        uint32_t t_v = 0, t_blink = 0, t_btn = 0;
        bool run = false;

        bio_led(BIO_LED_ERROR, s_fail != 0);
        for (;;) {
            uint32_t now = HAL_GetTick();
            uint16_t ch = bio_read_channels();
            bool link = net_hw_link();

            if (ch != last) { print_inputs(ch); last = ch; }
            if (link != last_link) { bio_log("  ethernet link %s\r\n", link ? "UP" : "DOWN"); last_link = link; }
            if ((uint32_t)(now - t_v) >= 5000u) { uint16_t v = v24_dv(); bio_log("  24 V = %u.%u V\r\n", v / 10u, v % 10u); t_v = now; }
            if ((uint32_t)(now - t_blink) >= 250u) { run = !run; bio_led(BIO_LED_RUN, run); t_blink = now; }
            bio_led(BIO_LED_LINK, link);
            bio_led(BIO_LED_SERVER, (ch & 0x0Fu) != 0u);   /* any of IN1..IN4 active */

            if (bio_factory_button()) {
                if (t_btn == 0u) t_btn = now | 1u;
                else if ((uint32_t)(now - t_btn) >= 5000u) {
                    bio_log("  WATCHDOG TEST: refresh stopped, the board must reset within about 7 s.\r\n");
                    bio_log("  (if it does not: check JP1 and the TPS3823)\r\n");
                    for (;;) { }                            /* bio_tick_1ms stops refreshing after 5 s */
                }
            } else {
                t_btn = 0;
            }
            bio_watchdog_kick();
            HAL_Delay(20);
        }
    }
}
