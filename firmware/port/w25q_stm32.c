/*
 * flash_if.h on the FAM-GW board: Winbond W25Q64JV on SPI2, chip select FLASH_CS.
 * Standard SPI commands only (no quad mode).
 *
 * Without the chip (bench board before the flash module is fitted) the first
 * page of each of the two settings sectors is kept in the STM32 backup SRAM,
 * so settings saved from the web page survive the reset that follows the save
 * (and any watchdog reset), but not a power cycle. Everything else fails as
 * before, so the event log and OTA still see "no flash".
 *
 * Bring-up help: at the first detection the clock is chosen from the slowest
 * of a few speeds that read the ID reliably (wires on a bench board are long),
 * write protection left in the status registers is cleared, and every failed
 * write enable, erase or program is logged with the status register.
 */
#include <string.h>
#include "main.h"
#include "flash_if.h"
#include "app_config.h"
#include "board_io.h"

#define CMD_WRITE_ENABLE   0x06u
#define CMD_READ_STATUS1   0x05u
#define CMD_READ_STATUS2   0x35u
#define CMD_READ_STATUS3   0x15u
#define CMD_WRITE_STATUS1  0x01u
#define CMD_WRITE_STATUS2  0x31u
#define CMD_WRITE_STATUS3  0x11u
#define CMD_GLOBAL_UNLOCK  0x98u
#define CMD_READ_DATA      0x03u
#define CMD_PAGE_PROGRAM   0x02u
#define CMD_SECTOR_ERASE   0x20u
#define CMD_JEDEC_ID       0x9Fu
#define CMD_RELEASE_PD     0xABu
#define SR1_BUSY           0x01u
#define SR1_WEL            0x02u
#define SR1_PROTECT        0x7Cu   /* BP0..BP2, TB, SEC */
#define SR1_SRP            0x80u
#define SR2_QE             0x02u
#define SR2_CMP            0x40u
#define SR3_WPS            0x04u

#define TIMEOUT_PROGRAM_MS 10u     /* datasheet max 3 ms   */
#define TIMEOUT_ERASE_MS   500u    /* datasheet max 400 ms */
#define TIMEOUT_STATUS_MS  30u     /* datasheet max 15 ms  */
#define ID_READS           32u     /* identical ID reads needed at a speed */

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

/* --------------------------------------------------- detection and status */

static uint8_t read_reg(uint8_t cmd)
{
    uint8_t v = 0xFFu;
    cs_low();
    (void)tx(&cmd, 1);
    (void)rx(&v, 1);
    cs_high();
    return v;
}

/* A few failures are worth logging in detail; after that, stay quiet. */
static unsigned s_err_logs;
#define LOG_ERR(...) do { if (s_err_logs < 8u) { s_err_logs++; bio_log(__VA_ARGS__); } } while (0)

static bool write_enable(void)
{
    uint8_t sr = 0;
    unsigned i;

    for (i = 0; i < 4u; i++) {         /* a retry costs microseconds */
        (void)simple(CMD_WRITE_ENABLE);
        sr = read_reg(CMD_READ_STATUS1);
        if (sr & SR1_WEL) {
            return true;
        }
    }
    LOG_ERR("flash: write enable not accepted (status %02X)\r\n", sr);
    return false;
}

static void write_reg(uint8_t cmd, uint8_t val)
{
    uint8_t b[2] = { cmd, val };

    if (!write_enable()) {
        return;
    }
    cs_low();
    (void)tx(b, 2);
    cs_high();
    (void)wait_ready(TIMEOUT_STATUS_MS);
}

static bool read_id(uint8_t id[3])
{
    uint8_t c = CMD_JEDEC_ID;

    id[0] = id[1] = id[2] = 0;
    cs_low();
    (void)tx(&c, 1);
    (void)rx(id, 3);
    cs_high();
    /* id[0] = manufacturer (0xEF Winbond), id[2] = log2(capacity) */
    return !(id[0] == 0x00u || id[0] == 0xFFu || id[2] < 16u || id[2] > 25u);
}

static void set_prescaler(uint32_t p)
{
    hspi2.Init.BaudRatePrescaler = p;
    (void)HAL_SPI_Init(&hspi2);
}

/* True if the ID reads the same, and valid, ID_READS times in a row. */
static bool id_stable(uint8_t id[3])
{
    uint8_t again[3];
    unsigned i;

    if (!read_id(id)) {
        return false;
    }
    for (i = 1; i < ID_READS; i++) {
        if (!read_id(again) || memcmp(again, id, 3) != 0) {
            return false;
        }
    }
    return true;
}

/*
 * SPI2 runs from APB1 (42 MHz). Find the fastest speed that reads the ID
 * reliably and use the next slower one, for margin on long wires. The data
 * rate needed is small: even 2.6 MHz reads an OTA image in a few seconds.
 */
static bool choose_speed(uint8_t id[3], unsigned *khz)
{
    static const uint32_t presc[] = { SPI_BAUDRATEPRESCALER_4, SPI_BAUDRATEPRESCALER_8,
                                      SPI_BAUDRATEPRESCALER_16, SPI_BAUDRATEPRESCALER_32 };
    static const unsigned div[] = { 4u, 8u, 16u, 32u };
    const unsigned n = sizeof div / sizeof div[0];
    unsigned i;

    for (i = 0; i < n; i++) {
        set_prescaler(presc[i]);
        if (id_stable(id)) {
            if (i + 1u < n) {
                set_prescaler(presc[i + 1u]);
                if (id_stable(id)) {
                    i++;
                } else {
                    set_prescaler(presc[i]);
                }
            }
            *khz = 42000u / div[i];
            return true;
        }
    }
    return false;
}

/* Clear block protection left set by the factory or a programmer. */
static void unlock(void)
{
    uint8_t sr1 = read_reg(CMD_READ_STATUS1), sr2 = read_reg(CMD_READ_STATUS2), sr3 = read_reg(CMD_READ_STATUS3);

    bio_log("flash: status registers %02X %02X %02X\r\n", sr1, sr2, sr3);
    if (!((sr1 & (SR1_PROTECT | SR1_SRP)) || (sr2 & SR2_CMP) || (sr3 & SR3_WPS))) {
        return;
    }
    bio_log("flash: write protection is set, clearing it\r\n");
    if (sr1 & (SR1_PROTECT | SR1_SRP)) write_reg(CMD_WRITE_STATUS1, 0x00u);
    if (sr2 & SR2_CMP)                 write_reg(CMD_WRITE_STATUS2, (uint8_t)(sr2 & SR2_QE));
    if (sr3 & SR3_WPS)                 write_reg(CMD_WRITE_STATUS3, (uint8_t)(sr3 & ~SR3_WPS));
    if (write_enable()) {
        (void)simple(CMD_GLOBAL_UNLOCK);
        (void)wait_ready(TIMEOUT_STATUS_MS);
    }
    bio_log("flash: status registers now %02X %02X %02X\r\n",
            read_reg(CMD_READ_STATUS1), read_reg(CMD_READ_STATUS2), read_reg(CMD_READ_STATUS3));
}

/*
 * Write enable must end after exactly 8 clocks. Ringing on a long CLK wire
 * can add a clock edge: reads still work, but the chip ignores every write
 * command. Find pin edge speed and SPI clock at which write enable works.
 */
#define CMD_WRITE_DISABLE  0x04u

static void set_pin_speed(uint32_t speed)
{
    GPIO_InitTypeDef g;

    memset(&g, 0, sizeof g);
    g.Pin = FLASH_SCK_Pin | FLASH_MISO_Pin | FLASH_MOSI_Pin;
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = speed;
    g.Alternate = GPIO_AF5_SPI2;
    HAL_GPIO_Init(GPIOB, &g);
}

static bool wel_works(void)
{
    unsigned i;
    uint8_t sr;

    for (i = 0; i < 64u; i++) {
        (void)simple(CMD_WRITE_ENABLE);
        sr = read_reg(CMD_READ_STATUS1);
        (void)simple(CMD_WRITE_DISABLE);
        if (!(sr & SR1_WEL) || (read_reg(CMD_READ_STATUS1) & SR1_WEL)) {
            return false;
        }
    }
    return true;
}

static void tune_for_writes(void)
{
    static const struct { uint32_t pin; uint32_t presc; unsigned div; const char *edges; } c[] = {
        /* Slow edges stop the ringing but are only rated to about 2 MHz, so
         * they come with a slow clock. 1.3 MHz is plenty: settings and the
         * event log write a page at a time, an OTA image reads in seconds. */
        { GPIO_SPEED_FREQ_LOW,       SPI_BAUDRATEPRESCALER_32, 32u, "slow" },
        { GPIO_SPEED_FREQ_LOW,       SPI_BAUDRATEPRESCALER_64, 64u, "slow" },
        { GPIO_SPEED_FREQ_MEDIUM,    SPI_BAUDRATEPRESCALER_32, 32u, "medium" },
        { GPIO_SPEED_FREQ_LOW,       SPI_BAUDRATEPRESCALER_16, 16u, "slow" },
        { GPIO_SPEED_FREQ_MEDIUM,    SPI_BAUDRATEPRESCALER_8,  8u,  "medium" },
        { GPIO_SPEED_FREQ_VERY_HIGH, SPI_BAUDRATEPRESCALER_8,  8u,  "fast" },
    };
    uint8_t id[3];
    unsigned i;

    for (i = 0; i < sizeof c / sizeof c[0]; i++) {
        set_pin_speed(c[i].pin);
        set_prescaler(c[i].presc);
        if (id_stable(id) && wel_works()) {
            bio_log("flash: write enable works with %s edges, SPI %u kHz\r\n", c[i].edges, 42000u / c[i].div);
            return;
        }
        bio_log("flash: write enable fails with %s edges, SPI %u kHz\r\n", c[i].edges, 42000u / c[i].div);
    }
    bio_log("flash: write enable never works: check CLK and DI wires, GND, pins 3 and 7 at 3V\r\n");
    set_pin_speed(c[0].pin);
    set_prescaler(c[0].presc);
}

/* Erase, write a page and read it back in the last sector (unused). */
#define TEST_ADDR  0x7FF000u

static void write_test(void)
{
    static uint8_t w[FL_PAGE_SIZE], r[FL_PAGE_SIZE];
    unsigned i, diff = 0;
    bool ok;

    for (i = 0; i < FL_PAGE_SIZE; i++) {
        w[i] = (uint8_t)(i * 7u + 0x5Au);
    }
    ok = fl_erase_sector(TEST_ADDR) && fl_program(TEST_ADDR, w, FL_PAGE_SIZE)
      && fl_read(TEST_ADDR, r, FL_PAGE_SIZE);
    if (ok) {
        for (i = 0; i < FL_PAGE_SIZE; i++) {
            diff += (r[i] != w[i]) ? 1u : 0u;
        }
    }
    bio_log("flash: write test %s (%u of %u bytes wrong)\r\n", (ok && diff == 0u) ? "OK" : "FAILED",
            ok ? diff : (unsigned)FL_PAGE_SIZE, (unsigned)FL_PAGE_SIZE);
    if (ok && diff == 0u) {
        return;
    }
    /*
     * Where did the data go? Bytes 00 written one at a time (no read-back
     * logic) at 8 addresses, then a look at what each address and its
     * neighbours hold. Also: does the sector still read FF after an erase?
     */
    {
        static const uint32_t off[] = { 0x000u, 0x001u, 0x002u, 0x010u, 0x080u, 0x100u, 0x400u, 0x800u };
        uint8_t hdr[5], v;
        unsigned k, ff = 0;

        (void)fl_erase_sector(TEST_ADDR);
        (void)fl_read(TEST_ADDR, r, FL_PAGE_SIZE);
        for (i = 0; i < FL_PAGE_SIZE; i++) ff += (r[i] == 0xFFu) ? 1u : 0u;
        bio_log("flash:   after erase %u of 256 bytes read FF\r\n", ff);
        for (k = 0; k < sizeof off / sizeof off[0]; k++) {
            (void)wait_ready(TIMEOUT_ERASE_MS);
            (void)write_enable();
            cmd_addr(CMD_PAGE_PROGRAM, TEST_ADDR + off[k], hdr);
            hdr[4] = 0x00u;
            cs_low();
            (void)tx(hdr, 5);
            cs_high();
            (void)wait_ready(TIMEOUT_PROGRAM_MS);
            (void)fl_read(TEST_ADDR + off[k], &v, 1);
            bio_log("flash:   byte 00 at +%03lX reads %02X (status %02X)\r\n",
                    (unsigned long)off[k], v, read_reg(CMD_READ_STATUS1));
        }
        (void)fl_read(TEST_ADDR, r, FL_PAGE_SIZE);
        ff = 0;
        for (i = 0; i < FL_PAGE_SIZE; i++) ff += (r[i] != 0xFFu) ? 1u : 0u;
        bio_log("flash:   first page now has %u bytes not FF: %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
                ff, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
    }
    /*
     * Does a read with an address work? The SFDP table is fixed in the chip
     * and starts with "SFDP" (53 46 44 50).
     */
    {
        uint8_t h5[5] = { 0x5Au, 0, 0, 0, 0 }, s[8];

        cs_low();
        (void)tx(h5, 5);
        (void)rx(s, 8);
        cs_high();
        bio_log("flash:   SFDP reads %02X %02X %02X %02X %02X %02X %02X %02X (expected 53 46 44 50 ...)\r\n",
                s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]);
    }
    /*
     * Does the chip really work on the cells? Sector erase keeps it busy for
     * tens of ms (typ. 45), page program for hundreds of us (typ. 400).
     */
    {
        uint8_t hdr[4], sr;
        uint32_t t0, polls = 0;

        (void)write_enable();
        cmd_addr(CMD_SECTOR_ERASE, TEST_ADDR, hdr);
        cs_low();
        (void)tx(hdr, 4);
        cs_high();
        t0 = HAL_GetTick();
        do {
            sr = read_reg(CMD_READ_STATUS1);
            polls++;
        } while ((sr & SR1_BUSY) && (uint32_t)(HAL_GetTick() - t0) < TIMEOUT_ERASE_MS);
        bio_log("flash:   erase kept the chip busy %lu ms (%lu status reads)\r\n",
                (unsigned long)(HAL_GetTick() - t0), (unsigned long)polls);

        (void)write_enable();
        cmd_addr(CMD_PAGE_PROGRAM, TEST_ADDR, hdr);
        cs_low();
        (void)tx(hdr, 4);
        (void)tx(w, FL_PAGE_SIZE);
        cs_high();
        polls = 0;
        t0 = HAL_GetTick();
        do {
            sr = read_reg(CMD_READ_STATUS1);
            polls++;
        } while ((sr & SR1_BUSY) && (uint32_t)(HAL_GetTick() - t0) < TIMEOUT_PROGRAM_MS);
        bio_log("flash:   program kept the chip busy for %lu status reads (one read is about 15 us)\r\n",
                (unsigned long)polls);
    }
}

bool fl_init(uint32_t *size_bytes)
{
    static bool reported;
    static uint32_t size;
    uint8_t id[3];
    unsigned khz = 0;

    if (s_chip == 1) {                 /* already set up: just report the size */
        *size_bytes = size;
        return true;
    }
    cs_high();
    (void)simple(CMD_RELEASE_PD);      /* in case it was left in power-down */
    HAL_Delay(1);
    if (!choose_speed(id, &khz)) {
        s_chip = 0;
        return false;
    }
    size = 1ul << id[2];               /* W25Q64: 0x17 -> 8 MB */
    *size_bytes = size;
    if (!wait_ready(TIMEOUT_ERASE_MS)) {
        s_chip = 0;
        return false;
    }
    s_chip = 1;
    if (!reported) {
        reported = true;
        bio_log("flash: ID %02X %02X %02X (%lu KB), SPI %u kHz\r\n",
                id[0], id[1], id[2], (unsigned long)(size / 1024u), khz);
        tune_for_writes();
        unlock();
        write_test();
    }
    return true;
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

/*
 * True if the chip ignored the command just sent: write enable still set and
 * not busy. A program or erase that started clears WEL when it ends.
 */
static bool rejected(void)
{
    uint8_t sr = read_reg(CMD_READ_STATUS1);
    return (sr & SR1_WEL) && !(sr & SR1_BUSY);
}

/*
 * Program a short piece and read it back. Short pieces, because the chip
 * drops a whole program command if a clock edge is lost or added anywhere in
 * it; reading back, because a dropped command looks like success otherwise.
 * NOR programming only clears bits, so the expected result is old AND new.
 */
#define PROG_CHUNK  32u
#define PROG_TRIES  4u

static bool program_chunk(uint32_t addr, const uint8_t *src, uint32_t n)
{
    uint8_t h[4], old[PROG_CHUNK], rd[PROG_CHUNK];
    unsigned t, rej = 0, bad = 0;
    uint32_t i;
    bool ok;

    if (!fl_read(addr, old, n)) {
        return false;
    }
    for (i = 0; i < n; i++) {
        old[i] &= src[i];              /* now: what the chip should hold */
    }
    for (t = 0; t < PROG_TRIES; t++) {
        if (!wait_ready(TIMEOUT_ERASE_MS) || !write_enable()) {
            LOG_ERR("flash: program at %06lX not started\r\n", (unsigned long)addr);
            return false;
        }
        cmd_addr(CMD_PAGE_PROGRAM, addr, h);
        cs_low();
        ok = tx(h, 4) && tx(src, (uint16_t)n);
        cs_high();
        if (ok && rejected()) {
            (void)simple(CMD_WRITE_DISABLE);
            rej++;
            continue;
        }
        if (!ok || !wait_ready(TIMEOUT_PROGRAM_MS)) {
            LOG_ERR("flash: program at %06lX failed (status %02X)\r\n", (unsigned long)addr, read_reg(CMD_READ_STATUS1));
            return false;
        }
        if (fl_read(addr, rd, n) && memcmp(rd, old, n) == 0) {
            if (t > 0u) {
                LOG_ERR("flash: program at %06lX needed %u tries\r\n", (unsigned long)addr, t + 1u);
            }
            return true;
        }
        bad++;
    }
    LOG_ERR("flash: program at %06lX failed: %u ignored by the chip, %u read back wrong\r\n",
            (unsigned long)addr, rej, bad);
    if (bad) {
        LOG_ERR("flash:   expected %02X %02X %02X %02X, read %02X %02X %02X %02X\r\n",
                old[0], old[1], old[2], old[3], rd[0], rd[1], rd[2], rd[3]);
    }
    return false;
}

bool fl_program(uint32_t addr, const void *buf, uint32_t len)
{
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
    {
        const uint8_t *src = (const uint8_t *)buf;
        uint32_t done = 0, n;

        while (done < len) {
            n = len - done;
            if (n > PROG_CHUNK) {
                n = PROG_CHUNK;
            }
            if (!program_chunk(addr + done, src + done, n)) {
                return false;
            }
            done += n;
        }
    }
    return true;
}

bool fl_erase_sector(uint32_t addr)
{
    uint8_t h[4];
    unsigned t;
    bool ok;

    if (!chip_present()) {
        uint8_t *p = emu_page(addr & ~(FL_SECTOR_SIZE - 1u), FL_PAGE_SIZE);
        if (p == NULL) {
            return false;
        }
        memset(p, 0xFF, FL_PAGE_SIZE);
        return true;
    }
    for (t = 0; t < PROG_TRIES; t++) {
        if (!wait_ready(TIMEOUT_ERASE_MS) || !write_enable()) {
            LOG_ERR("flash: erase at %06lX not started\r\n", (unsigned long)addr);
            return false;
        }
        cmd_addr(CMD_SECTOR_ERASE, addr & ~(FL_SECTOR_SIZE - 1u), h);
        cs_low();
        ok = tx(h, 4);
        cs_high();
        if (ok && rejected()) {
            (void)simple(CMD_WRITE_DISABLE);
            continue;
        }
        if (!ok || !wait_ready(TIMEOUT_ERASE_MS)) {
            LOG_ERR("flash: erase at %06lX failed (status %02X)\r\n", (unsigned long)addr, read_reg(CMD_READ_STATUS1));
            return false;
        }
        if (t > 0u) {
            LOG_ERR("flash: erase at %06lX needed %u tries\r\n", (unsigned long)addr, t + 1u);
        }
        return true;
    }
    LOG_ERR("flash: erase at %06lX ignored by the chip %u times\r\n", (unsigned long)addr, PROG_TRIES);
    return false;
}
