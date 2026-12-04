/*
 * flash_if.h on the FAM-GW board: Winbond W25Q64JV on SPI2, chip select FLASH_CS.
 * Standard SPI commands only (no quad mode).
 *
 * Without the chip (bench board before the flash module is fitted) the first
 * page of each of the two settings sectors is kept in the STM32 backup SRAM,
 * so settings saved from the web page survive the reset that follows the save
 * (and any watchdog reset), but not a power cycle. Everything else fails as
 * before, so the event log and OTA still see "no flash".
 */
#include <string.h>
#include "main.h"
#include "flash_if.h"
#include "app_config.h"
#include "board_io.h"

#define CMD_WRITE_ENABLE   0x06u
#define CMD_READ_STATUS1   0x05u
#define CMD_READ_DATA      0x03u
#define CMD_PAGE_PROGRAM   0x02u
#define CMD_SECTOR_ERASE   0x20u
#define CMD_JEDEC_ID       0x9Fu
#define CMD_RELEASE_PD     0xABu
#define SR1_BUSY           0x01u

#define TIMEOUT_PROGRAM_MS 5u      /* datasheet max 3 ms   */
#define TIMEOUT_ERASE_MS   500u    /* datasheet max 400 ms */

extern SPI_HandleTypeDef hspi2;

static void cs_low(void)  { HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_RESET); }
static void cs_high(void) { HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET); }

static bool tx(const uint8_t *p, uint16_t n) { return HAL_SPI_Transmit(&hspi2, (uint8_t *)p, n, 50) == HAL_OK; }
static bool rx(uint8_t *p, uint16_t n)       { return HAL_SPI_Receive(&hspi2, p, n, 50) == HAL_OK; }

static void cmd_addr(uint8_t c, uint32_t a, uint8_t out[4])
{
    out[0] = c;
    out[1] = (uint8_t)(a >> 16);
    out[2] = (uint8_t)(a >> 8);
    out[3] = (uint8_t)a;
}

static bool simple(uint8_t c)
{
    bool ok;
    cs_low();
    ok = tx(&c, 1);
    cs_high();
    return ok;
}

static bool wait_ready(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();
    uint8_t c = CMD_READ_STATUS1, sr = SR1_BUSY;

    do {
        cs_low();
        (void)tx(&c, 1);
        (void)rx(&sr, 1);
        cs_high();
        if (!(sr & SR1_BUSY)) {
            return true;
        }
    } while ((uint32_t)(HAL_GetTick() - t0) < timeout_ms);
    return false;
}

/* ---------------------------------------------- settings without the chip */

#define EMU_SECTORS 2u
static int8_t s_chip = -1;             /* -1 not probed yet, 0 absent, 1 present */
static bool   s_emu_noted;

/* The two settings pages live at the start of the 4 KB backup SRAM. */
static uint8_t *emu_page(uint32_t addr, uint32_t len)
{
    uint32_t off, s;

    if (addr < APP_CFG_BASE || addr >= APP_CFG_BASE + EMU_SECTORS * FL_SECTOR_SIZE) {
        return NULL;
    }
    off = addr - APP_CFG_BASE;
    s = off / FL_SECTOR_SIZE;
    off %= FL_SECTOR_SIZE;
    if (off + len > FL_PAGE_SIZE) {
        return NULL;
    }
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
    __HAL_RCC_BKPSRAM_CLK_ENABLE();
    return (uint8_t *)BKPSRAM_BASE + s * FL_PAGE_SIZE + off;
}

static bool chip_present(void)
{
    uint32_t size;

    if (s_chip < 0) {
        (void)fl_init(&size);
    }
    return s_chip == 1;
}

bool fl_init(uint32_t *size_bytes)
{
    uint8_t c = CMD_JEDEC_ID, id[3] = { 0, 0, 0 };

    cs_high();
    (void)simple(CMD_RELEASE_PD);      /* in case it was left in power-down */
    HAL_Delay(1);
    cs_low();
    (void)tx(&c, 1);
    (void)rx(id, 3);
    cs_high();
    /* id[0] = manufacturer (0xEF Winbond), id[2] = log2(capacity) */
    if (id[0] == 0x00u || id[0] == 0xFFu || id[2] < 16u || id[2] > 25u) {
        s_chip = 0;
        return false;
    }
    *size_bytes = 1ul << id[2];        /* W25Q64: 0x17 -> 8 MB */
    s_chip = wait_ready(TIMEOUT_ERASE_MS) ? 1 : 0;
    return s_chip == 1;
}

bool fl_read(uint32_t addr, void *buf, uint32_t len)
{
    uint8_t h[4];
    bool ok;

    if (!chip_present()) {
        const uint8_t *p = emu_page(addr, len);
        if (p == NULL) {
            return false;
        }
        memcpy(buf, p, len);
        return true;
    }
    if (!wait_ready(TIMEOUT_ERASE_MS)) {
        return false;
    }
    cmd_addr(CMD_READ_DATA, addr, h);
    cs_low();
    ok = tx(h, 4) && rx((uint8_t *)buf, (uint16_t)len);
    cs_high();
    return ok;
}

bool fl_program(uint32_t addr, const void *buf, uint32_t len)
{
    uint8_t h[4];
    bool ok;

    if (len == 0u || len > FL_PAGE_SIZE || (addr % FL_PAGE_SIZE) + len > FL_PAGE_SIZE) {
        return false;                  /* caller must stay inside one page */
    }
    if (!chip_present()) {
        uint8_t *p = emu_page(addr, len);
        const uint8_t *src = (const uint8_t *)buf;
        uint32_t i;
        if (p == NULL) {
            return false;
        }
        for (i = 0; i < len; i++) {
            p[i] &= src[i];            /* NOR: programming only clears bits */
        }
        if (!s_emu_noted) {
            s_emu_noted = true;
            bio_log("flash not found: settings kept in backup RAM until power off\r\n");
        }
        return true;
    }
    if (!wait_ready(TIMEOUT_ERASE_MS) || !simple(CMD_WRITE_ENABLE)) {
        return false;
    }
    cmd_addr(CMD_PAGE_PROGRAM, addr, h);
    cs_low();
    ok = tx(h, 4) && tx((const uint8_t *)buf, (uint16_t)len);
    cs_high();
    return ok && wait_ready(TIMEOUT_PROGRAM_MS);
}

bool fl_erase_sector(uint32_t addr)
{
    uint8_t h[4];
    bool ok;

    if (!chip_present()) {
        uint8_t *p = emu_page(addr & ~(FL_SECTOR_SIZE - 1u), FL_PAGE_SIZE);
        if (p == NULL) {
            return false;
        }
        memset(p, 0xFF, FL_PAGE_SIZE);
        return true;
    }
    if (!wait_ready(TIMEOUT_ERASE_MS) || !simple(CMD_WRITE_ENABLE)) {
        return false;
    }
    cmd_addr(CMD_SECTOR_ERASE, addr & ~(FL_SECTOR_SIZE - 1u), h);
    cs_low();
    ok = tx(h, 4);
    cs_high();
    return ok && wait_ready(TIMEOUT_ERASE_MS);
}
