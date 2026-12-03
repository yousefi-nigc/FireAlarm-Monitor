/*
 * board_io.h on the FAM-GW board (STM32F407 + HAL from STM32CubeMX).
 *
 * Uses the pin labels defined in firmware/cubemx/FAM-GW.ioc; CubeMX turns them
 * into IN1_Pin / IN1_GPIO_Port ... in main.h, and the handles below.
 *
 * Watchdog strategy: the TPS3823 times out after about 1.6 s, and some network
 * calls (TCP connect) may block longer. So the hardware watchdogs are refreshed
 * from the 1 ms tick (bio_tick_1ms), but ONLY while the main loop has reported
 * itself alive (bio_watchdog_kick) within the last BIO_ALIVE_TIMEOUT_MS.
 * A stuck main loop therefore still resets the board.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "main.h"
#include "board_io.h"
#include "bio_diag.h"

#define BIO_ALIVE_TIMEOUT_MS   5000u
#define BIO_WDI_PERIOD_MS      200u
#define BIO_RTC_VALID_MAGIC    0x46414Du       /* "FAM" in backup register 0 */
#define EEPROM_ADDR            (0x50u << 1)
#define EEPROM_EUI48_OFFSET    0xFAu

/* STM32F4DISCOVERY: PA9 (USART1 TX, the debug port of the design) is also the
 * board's USB OTG VBUS line; its capacitor and LED distort the signal so the
 * log arrives garbled. With BIO_LOG_MIRROR_USART3 = 1 every log line is also
 * sent on USART3 TX = PD8 (115200 8N1), which is free on the Discovery.
 * Set it to 0 once USART3 is used on the expansion connector (RS485 / 4G). */
#ifndef BIO_LOG_MIRROR_USART3
#define BIO_LOG_MIRROR_USART3  1
#endif

extern ADC_HandleTypeDef  hadc1;
extern I2C_HandleTypeDef  hi2c1;
extern IWDG_HandleTypeDef hiwdg;
extern RTC_HandleTypeDef  hrtc;
extern UART_HandleTypeDef huart1;
#if BIO_LOG_MIRROR_USART3
extern UART_HandleTypeDef huart3;
#endif

static volatile uint32_t s_alive_ms;
static volatile bool     s_loop_running;   /* main loop has kicked at least once */
static volatile bool     s_stuck_saved;
static volatile diag_stage_t s_stage;
static const char *s_boot_reason;

#define DIAG_MAGIC        0xD1A60000u
#define DIAG_KIND_STUCK   1u
#define DIAG_KIND_FAULT   2u
static void diag_save(uint32_t kind, uint32_t pc, uint32_t lr, uint32_t cfsr, uint32_t hfsr);

/* ------------------------------------------------------------------ time */

uint32_t bio_millis(void) { return HAL_GetTick(); }

/* Days since 1970-01-01 for a civil date (H. Hinnant's algorithm). */
static int32_t days_from_civil(int32_t y, uint32_t m, uint32_t d)
{
    int32_t era;
    uint32_t yoe, doy, doe;

    y -= (m <= 2u) ? 1 : 0;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (uint32_t)(y - era * 400);
    doy = (153u * (m + (m > 2u ? (uint32_t)-3 : 9u)) + 2u) / 5u + d - 1u;
    doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int32_t)doe - 719468;
}

static void civil_from_days(int32_t z, int32_t *y, uint32_t *m, uint32_t *d)
{
    int32_t era;
    uint32_t doe, yoe, doy, mp;

    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (uint32_t)(z - era * 146097);
    yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    *y = (int32_t)yoe + era * 400;
    doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    mp = (5u * doy + 2u) / 153u;
    *d = doy - (153u * mp + 2u) / 5u + 1u;
    *m = mp < 10u ? mp + 3u : mp - 9u;
    *y += (*m <= 2u) ? 1 : 0;
}

uint64_t bio_unix_ms(void)
{
    RTC_TimeTypeDef t;
    RTC_DateTypeDef d;
    uint64_t secs;
    uint32_t ms;

    if (HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR0) != BIO_RTC_VALID_MAGIC) {
        return 0;                                /* never synchronised */
    }
    HAL_RTC_GetTime(&hrtc, &t, RTC_FORMAT_BIN);  /* time first, then date */
    HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN);
    secs = (uint64_t)days_from_civil(2000 + d.Year, d.Month, d.Date) * 86400u
         + t.Hours * 3600u + t.Minutes * 60u + t.Seconds;
    ms = ((t.SecondFraction - t.SubSeconds) * 1000u) / (t.SecondFraction + 1u);
    return secs * 1000u + ms;
}

void bio_set_unix_ms(uint64_t unix_ms)
{
    RTC_TimeTypeDef t;
    RTC_DateTypeDef d;
    uint64_t secs = unix_ms / 1000u;
    int32_t y;
    uint32_t m, day, sod;

    civil_from_days((int32_t)(secs / 86400u), &y, &m, &day);
    sod = (uint32_t)(secs % 86400u);
    memset(&t, 0, sizeof t);
    memset(&d, 0, sizeof d);
    t.Hours = (uint8_t)(sod / 3600u);
    t.Minutes = (uint8_t)((sod / 60u) % 60u);
    t.Seconds = (uint8_t)(sod % 60u);
    d.Year = (uint8_t)(y - 2000);
    d.Month = (uint8_t)m;
    d.Date = (uint8_t)day;
    d.WeekDay = (uint8_t)(((secs / 86400u) + 4u) % 7u);   /* 1970-01-01 was Thursday */
    if (d.WeekDay == 0u) {
        d.WeekDay = RTC_WEEKDAY_SUNDAY;
    }
    HAL_RTC_SetTime(&hrtc, &t, RTC_FORMAT_BIN);
    HAL_RTC_SetDate(&hrtc, &d, RTC_FORMAT_BIN);
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR0, BIO_RTC_VALID_MAGIC);
}

/* ---------------------------------------------------------------- inputs */

typedef struct { GPIO_TypeDef *port; uint16_t pin; } pin_t;

static const pin_t k_inputs[8] = {
    { IN1_GPIO_Port, IN1_Pin }, { IN2_GPIO_Port, IN2_Pin },
    { IN3_GPIO_Port, IN3_Pin }, { IN4_GPIO_Port, IN4_Pin },
    { IN5_GPIO_Port, IN5_Pin }, { IN6_GPIO_Port, IN6_Pin },
    { IN7_GPIO_Port, IN7_Pin }, { IN8_GPIO_Port, IN8_Pin },
};

uint16_t bio_read_channels(void)
{
    uint16_t v = 0;
    unsigned i;

    for (i = 0; i < 8u; i++) {
        /* optocoupler pulls the pin LOW when the field input is active */
        if (HAL_GPIO_ReadPin(k_inputs[i].port, k_inputs[i].pin) == GPIO_PIN_RESET) {
            v |= (uint16_t)(1u << i);
        }
    }
    /* NC door switch to GND: HIGH means the enclosure is open */
    if (HAL_GPIO_ReadPin(TAMPER_GPIO_Port, TAMPER_Pin) == GPIO_PIN_SET) {
        v |= (uint16_t)(1u << 8);
    }
    return v;
}

bool bio_factory_button(void)
{
    return HAL_GPIO_ReadPin(BTN_FACTORY_GPIO_Port, BTN_FACTORY_Pin) == GPIO_PIN_RESET;
}

uint16_t bio_read_v24_raw(void)
{
    uint16_t v = 0;

    if (HAL_ADC_Start(&hadc1) == HAL_OK) {
        if (HAL_ADC_PollForConversion(&hadc1, 2) == HAL_OK) {
            v = (uint16_t)HAL_ADC_GetValue(&hadc1);
        }
        HAL_ADC_Stop(&hadc1);
    }
    return v;
}

/* ------------------------------------------------------------------- LEDs */

void bio_led(bio_led_t led, bool on)
{
    static const pin_t k_leds[4] = {
        { LED_RUN_GPIO_Port, LED_RUN_Pin },   { LED_LINK_GPIO_Port, LED_LINK_Pin },
        { LED_SERVER_GPIO_Port, LED_SERVER_Pin }, { LED_ERROR_GPIO_Port, LED_ERROR_Pin },
    };
    HAL_GPIO_WritePin(k_leds[led].port, k_leds[led].pin, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* --------------------------------------------------------------- watchdog */

void bio_watchdog_kick(void)
{
    s_alive_ms = HAL_GetTick();
    s_loop_running = true;
}

/* Call from HAL_SYSTICK_Callback() (every 1 ms). */
void bio_tick_1ms(void)
{
    uint32_t now = HAL_GetTick();

    if ((uint32_t)(now - s_alive_ms) >= BIO_ALIVE_TIMEOUT_MS) {
        if (s_loop_running && !s_stuck_saved) {   /* record where, once */
            s_stuck_saved = true;
            diag_save(DIAG_KIND_STUCK, 0, 0, 0, 0);
        }
        return;                  /* main loop stuck: let the watchdogs bite */
    }
    if ((now % BIO_WDI_PERIOD_MS) == 0u) {
        HAL_GPIO_TogglePin(WDI_GPIO_Port, WDI_Pin);
        if (hiwdg.Instance != NULL) {             /* not before MX_IWDG_Init() */
            HAL_IWDG_Refresh(&hiwdg);
        }
    }
}

/* ------------------------------------------------------ reset diagnosis */

static const char *const k_stage_names[DIAG_STAGE_COUNT] = {
    "application", "PHY link", "DHCP", "web page", "SNTP", "TCP connect",
    "TLS handshake", "MQTT connect", "MQTT yield", "MQTT publish"
};

void diag_stage(diag_stage_t stage) { s_stage = stage; }

/* BKP1R = magic | kind, BKP2R = stage, BKP3R = PC, BKP4R = LR,
 * BKP5R = CFSR, BKP6R = HFSR. BKP0R is the RTC "time valid" flag. */
static void diag_save(uint32_t kind, uint32_t pc, uint32_t lr, uint32_t cfsr, uint32_t hfsr)
{
    PWR->CR |= PWR_CR_DBP;                        /* backup domain write access */
    RTC->BKP2R = (uint32_t)s_stage;
    RTC->BKP3R = pc;
    RTC->BKP4R = lr;
    RTC->BKP5R = cfsr;
    RTC->BKP6R = hfsr;
    RTC->BKP1R = DIAG_MAGIC | kind;               /* last: marks the record valid */
}

void diag_hardfault(uint32_t exc_return)
{
    /* Exception frame: r0 r1 r2 r3 r12 lr pc xpsr, on MSP or PSP. */
    const uint32_t *frame = (const uint32_t *)((exc_return & 4u) ? __get_PSP() : __get_MSP());
    uint32_t pc = 0, lr = 0;
    unsigned i;

    /* The compiler may have pushed a few registers in this handler before
       we got here; find the frame by its shape (xPSR Thumb bit, PC in flash). */
    for (i = 0; i < 16u; i++) {
        if ((frame[i + 7u] & 0x01000000u) != 0u
            && frame[i + 6u] >= FLASH_BASE && frame[i + 6u] < FLASH_BASE + 0x100000u) {
            pc = frame[i + 6u];
            lr = frame[i + 5u];
            break;
        }
    }
    diag_save(DIAG_KIND_FAULT, pc, lr, SCB->CFSR, SCB->HFSR);
}

void diag_report(void)
{
    uint32_t rec = RTC->BKP1R;
    uint32_t stage = RTC->BKP2R;
    const char *name = stage < DIAG_STAGE_COUNT ? k_stage_names[stage] : "?";

    if ((rec & 0xFFFF0000u) != DIAG_MAGIC) {
        return;
    }
    if ((rec & 0xFFFFu) == DIAG_KIND_FAULT) {
        bio_log("LAST RESET: HardFault at PC=0x%08lX LR=0x%08lX CFSR=0x%08lX HFSR=0x%08lX (in %s)\r\n",
                (unsigned long)RTC->BKP3R, (unsigned long)RTC->BKP4R,
                (unsigned long)RTC->BKP5R, (unsigned long)RTC->BKP6R, name);
    } else {
        bio_log("LAST RESET: main loop stuck for 5 s in: %s\r\n", name);
    }
    PWR->CR |= PWR_CR_DBP;
    RTC->BKP1R = 0;
}

/* ----------------------------------------------------------- misc / info */

bool bio_read_mac(uint8_t mac[6])
{
    return HAL_I2C_Mem_Read(&hi2c1, EEPROM_ADDR, EEPROM_EUI48_OFFSET,
                            I2C_MEMADD_SIZE_8BIT, mac, 6, 50) == HAL_OK;
}

void bio_reboot(void)
{
    NVIC_SystemReset();
}

const char *bio_boot_reason(void)
{
    if (s_boot_reason == NULL) {
        if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST))      s_boot_reason = "watchdog";
        else if (__HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST))  s_boot_reason = "software";
        else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PORRST))  s_boot_reason = "power_on";
        else if (__HAL_RCC_GET_FLAG(RCC_FLAG_BORRST))  s_boot_reason = "brown_out";
        else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PINRST))  s_boot_reason = "pin_or_ext_watchdog";
        else                                           s_boot_reason = "unknown";
        __HAL_RCC_CLEAR_RESET_FLAGS();
    }
    return s_boot_reason;
}

void bio_log(const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        if (n >= (int)sizeof buf) {
            n = (int)sizeof buf - 1;
        }
        HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)n, 50);
#if BIO_LOG_MIRROR_USART3
        HAL_UART_Transmit(&huart3, (uint8_t *)buf, (uint16_t)n, 50);
#endif
    }
}
