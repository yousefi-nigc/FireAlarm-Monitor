/*
 * FAM-GW bootloader (sectors 0-1 of the STM32F407, 32 KB).
 *
 * 1. If the external flash holds a verified update (state READY), back up the
 *    running application and install the update at 0x08008000 (boot_core.c).
 *    If an installed update never confirms (OTA_TRIAL_BOOTS restarts),
 *    restore the backup (rollback).
 * 2. Start the application if its vector table looks valid.
 * 3. Otherwise blink the ERROR LED and let the external watchdog reset the board,
 *    so the install is retried.
 *
 * Bare metal (CMSIS registers only), runs on the 16 MHz internal oscillator,
 * no interrupts. Internal flash erase/program routines run from RAM so the
 * external watchdog (TPS3823, about 1.6 s) can be refreshed while the CPU
 * would otherwise stall during a sector erase.
 */
#include <string.h>
#include "stm32f4xx.h"
#include "boot_core.h"
#include "ota_layout.h"

#define RAMFUNC __attribute__((section("RAMFUNC"), noinline))

/* Pins (same as the application, see firmware/cubemx/FAM-GW.ioc) */
#define WDI_PIN      1u     /* PD1  */
#define LED_RUN_PIN  12u    /* PD12 */
#define LED_ERR_PIN  15u    /* PD15 */
#define CS_PIN       12u    /* PB12 */

/* ---------------------------------------------------------------- GPIO */

static void gpio_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIODEN;
    (void)RCC->AHB1ENR;

    /* PD1, PD12, PD15 outputs */
    GPIOD->MODER = (GPIOD->MODER & ~((3u << (WDI_PIN * 2)) | (3u << (LED_RUN_PIN * 2)) | (3u << (LED_ERR_PIN * 2))))
                 | (1u << (WDI_PIN * 2)) | (1u << (LED_RUN_PIN * 2)) | (1u << (LED_ERR_PIN * 2));

    /* PB12 output (flash CS, high), PB13/14/15 alternate function 5 (SPI2) */
    GPIOB->BSRR = 1u << CS_PIN;
    GPIOB->MODER = (GPIOB->MODER & ~(0xFFu << 24)) | (1u << 24) | (2u << 26) | (2u << 28) | (2u << 30);
    GPIOB->OSPEEDR |= 0xFFu << 24;
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~0xFFF00000u) | (5u << 20) | (5u << 24) | (5u << 28);
}

/* Toggle the external watchdog input; also used from RAM functions. */
static inline void wdi_toggle(void) { GPIOD->ODR ^= 1u << WDI_PIN; }
static void kick(void) { wdi_toggle(); }

static void led(unsigned pin, int on) { GPIOD->BSRR = on ? (1u << pin) : (1u << (pin + 16u)); }

static void delay_ms(uint32_t ms)
{
    while (ms--) {
        volatile uint32_t n = 16000u / 4u;   /* about 1 ms at 16 MHz */
        while (n--) { }
    }
}

/* --------------------------------------------------- SPI2 + W25Q64 flash */

static void spi_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    (void)RCC->APB1ENR;
    SPI2->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI;     /* mode 0, fPCLK/2 = 8 MHz */
    SPI2->CR1 |= SPI_CR1_SPE;
}

static uint8_t spi_xfer(uint8_t b)
{
    while (!(SPI2->SR & SPI_SR_TXE)) { }
    *(volatile uint8_t *)&SPI2->DR = b;
    while (!(SPI2->SR & SPI_SR_RXNE)) { }
    return *(volatile uint8_t *)&SPI2->DR;
}

static void cs(int low)
{
    while (SPI2->SR & SPI_SR_BSY) { }
    GPIOB->BSRR = low ? (1u << (CS_PIN + 16u)) : (1u << CS_PIN);
}

static void ext_wait(void)
{
    uint8_t sr;
    uint32_t n = 0;
    do {
        cs(1); (void)spi_xfer(0x05u); sr = spi_xfer(0xFFu); cs(0);
        if (++n >= 2000u) { n = 0; kick(); }          /* sector erase can take 400 ms */
    } while (sr & 1u);
}

static void ext_cmd_addr(uint8_t c, uint32_t a)
{
    (void)spi_xfer(c);
    (void)spi_xfer((uint8_t)(a >> 16));
    (void)spi_xfer((uint8_t)(a >> 8));
    (void)spi_xfer((uint8_t)a);
}

static bool ext_read(uint32_t addr, void *buf, uint32_t len)
{
    uint8_t *p = (uint8_t *)buf;
    ext_wait();
    cs(1);
    ext_cmd_addr(0x03u, addr);
    while (len--) *p++ = spi_xfer(0xFFu);
    cs(0);
    return true;
}

static bool ext_program(uint32_t addr, const void *buf, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    ext_wait();
    cs(1); (void)spi_xfer(0x06u); cs(0);                      /* write enable */
    cs(1);
    ext_cmd_addr(0x02u, addr);
    while (len--) (void)spi_xfer(*p++);
    cs(0);
    ext_wait();
    return true;
}

static bool ext_erase(uint32_t addr)
{
    ext_wait();
    cs(1); (void)spi_xfer(0x06u); cs(0);                      /* write enable */
    cs(1);
    ext_cmd_addr(0x20u, addr & ~0xFFFu);                      /* 4 KB sector erase */
    cs(0);
    ext_wait();
    return true;
}

/* -------------------------------------------- internal flash (from RAM) */

#define FLASH_ERR (FLASH_SR_OPERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR)

RAMFUNC static bool flash_wait_ram(void)
{
    uint32_t n = 0;
    while (FLASH->SR & FLASH_SR_BSY) {
        if (++n >= 200000u) {             /* refresh the watchdog while waiting */
            n = 0;
            GPIOD->ODR ^= 1u << WDI_PIN;
        }
    }
    return (FLASH->SR & FLASH_ERR) == 0u;
}

RAMFUNC static bool flash_erase_sector_ram(uint32_t snb)
{
    FLASH->SR = FLASH_ERR | FLASH_SR_EOP;
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_SER | (snb << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    bool ok = flash_wait_ram();
    FLASH->CR = 0;
    return ok;
}

RAMFUNC static bool flash_program_words_ram(uint32_t addr, const uint32_t *w, uint32_t n)
{
    bool ok = true;
    FLASH->SR = FLASH_ERR | FLASH_SR_EOP;
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_PG;
    while (n-- && ok) {
        *(volatile uint32_t *)addr = *w++;
        addr += 4u;
        ok = flash_wait_ram();
    }
    FLASH->CR = 0;
    return ok;
}

static void flash_unlock(void)
{
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = 0x45670123u;
        FLASH->KEYR = 0xCDEF89ABu;
    }
}

static uint32_t sector_start(uint32_t s)
{
    if (s < 4u)  return 0x08000000u + s * 0x4000u;
    if (s == 4u) return 0x08010000u;
    return 0x08020000u + (s - 5u) * 0x20000u;
}

static bool int_erase(uint32_t addr, uint32_t len)
{
    uint32_t s;
    bool ok = true;

    flash_unlock();
    for (s = 2u; s < 12u && ok; s++) {                  /* never sectors 0-1 (bootloader) */
        uint32_t start = sector_start(s), end = (s == 11u) ? 0x08100000u : sector_start(s + 1u);
        if (end > addr && start < addr + len) {
            ok = flash_erase_sector_ram(s);
            kick();
        }
    }
    FLASH->CR |= FLASH_CR_LOCK;
    return ok;
}

static bool int_program(uint32_t addr, const void *buf, uint32_t len)
{
    static uint32_t w[64];                               /* 256 bytes */
    bool ok;

    if (addr < OTA_APP_BASE || len > sizeof w || (addr & 3u)) return false;
    memset(w, 0xFF, sizeof w);
    memcpy(w, buf, len);
    flash_unlock();
    ok = flash_program_words_ram(addr, w, (len + 3u) / 4u);
    FLASH->CR |= FLASH_CR_LOCK;
    return ok;
}

static bool int_read(uint32_t addr, void *buf, uint32_t len)
{
    memcpy(buf, (const void *)addr, len);
    return true;
}

/* ------------------------------------------------------------- start app */

static void jump_to_app(void)
{
    uint32_t sp = *(volatile uint32_t *)OTA_APP_BASE;
    uint32_t pc = *(volatile uint32_t *)(OTA_APP_BASE + 4u);

    __disable_irq();
    SPI2->CR1 = 0;
    RCC->APB1RSTR |= RCC_APB1RSTR_SPI2RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_SPI2RST;
    SysTick->CTRL = 0;
    SCB->VTOR = OTA_APP_BASE;
    __DSB();
    __ISB();
    __set_MSP(sp);
    __enable_irq();
    ((void (*)(void))pc)();
}

int main(void)
{
    static const boot_ops_t ops = {
        ext_read, ext_program, ext_erase, int_erase, int_program, int_read, kick,
        OTA_APP_BASE, OTA_APP_MAX_SIZE
    };
    boot_result_t r;
    unsigned i;

    gpio_init();
    kick();
    spi_init();
    (void)spi_xfer(0xFFu);
    cs(1); (void)spi_xfer(0xABu); cs(0);                 /* release power-down */
    delay_ms(1);

    led(LED_RUN_PIN, 1);
    r = boot_check_and_install(&ops);
    led(LED_RUN_PIN, 0);
    kick();

    if (r != BOOT_INSTALL_FAILED &&
        boot_vectors_ok(*(volatile uint32_t *)OTA_APP_BASE, *(volatile uint32_t *)(OTA_APP_BASE + 4u),
                        OTA_APP_BASE, OTA_APP_MAX_SIZE)) {
        jump_to_app();
    }

    /* no valid application: blink, then stop feeding the watchdog to retry */
    for (i = 0; i < 20u; i++) {
        led(LED_ERR_PIN, (int)(i & 1u));
        kick();
        delay_ms(100);
    }
    led(LED_ERR_PIN, 1);
    for (;;) { }
}
