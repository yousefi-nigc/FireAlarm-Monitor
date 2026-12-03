/*
 * RTC clock fallback (see clock_fallback.h).
 *
 * This file must NOT include main.h: main.h redefines RCC_LSE_ON and
 * RCC_RTCCLKSOURCE_LSE to call the functions below, and here we need the
 * original HAL values.
 */
#include "stm32f4xx_hal.h"
#include "clock_fallback.h"

#define LSI_NOMINAL_HZ     32000u
#define LSI_MIN_HZ         17000u     /* STM32F407 datasheet range of the LSI */
#define LSI_MAX_HZ         47000u
#define LSI_EDGES          8u         /* TIM5 input-capture prescaler: 1 capture per 8 LSI periods */
#define LSI_SAMPLES        16u
#define LSI_ASYNC_PREDIV   31u        /* LSI / 32 = about 1 kHz; sync divider then has 0.1 % steps */
#define RTC_TIMEOUT_MS     1000u

static bool     s_lse_ok;
static uint32_t s_lsi_hz = LSI_NOMINAL_HZ;

bool clk_lse_probe(uint32_t timeout_ms)
{
    uint32_t t0;

    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
    if ((RCC->BDCR & RCC_BDCR_LSERDY) == 0u) {
        RCC->BDCR |= RCC_BDCR_LSEON;
        t0 = HAL_GetTick();
        while ((RCC->BDCR & RCC_BDCR_LSERDY) == 0u && (uint32_t)(HAL_GetTick() - t0) < timeout_ms) {
        }
    }
    s_lse_ok = (RCC->BDCR & RCC_BDCR_LSERDY) != 0u;
    if (!s_lse_ok) {
        RCC->BDCR &= ~RCC_BDCR_LSEON;
    }
    return s_lse_ok;
}

bool clk_lse_ok(void)        { return s_lse_ok; }
uint32_t clk_lse_state(void) { return s_lse_ok ? RCC_LSE_ON : RCC_LSE_OFF; }
uint32_t clk_rtc_source(void){ return s_lse_ok ? RCC_RTCCLKSOURCE_LSE : RCC_RTCCLKSOURCE_LSI; }
uint32_t clk_lsi_hz(void)    { return s_lsi_hz; }

uint32_t clk_measure_lsi(void)
{
    uint32_t clk = HAL_RCC_GetPCLK1Freq();
    uint32_t prev = 0, sum = 0, n = 0, t0;
    bool have_prev = false;

    if ((RCC->CFGR & RCC_CFGR_PPRE1) != RCC_CFGR_PPRE1_DIV1) {
        clk *= 2u;                       /* APB1 timers run at 2 x PCLK1 when APB1 is divided */
    }
    if ((RCC->CSR & RCC_CSR_LSIRDY) == 0u) {
        return s_lsi_hz;
    }

    __HAL_RCC_TIM5_CLK_ENABLE();
    TIM5->CR1 = 0;
    TIM5->PSC = 0;
    TIM5->ARR = 0xFFFFFFFFu;             /* TIM5 is a 32-bit timer */
    TIM5->OR = TIM_OR_TI4_RMP_0;         /* TI4 input = LSI */
    TIM5->CCMR2 = TIM_CCMR2_CC4S_0 | TIM_CCMR2_IC4PSC;   /* IC4 on TI4, every 8th edge */
    TIM5->CCER = TIM_CCER_CC4E;
    TIM5->EGR = TIM_EGR_UG;
    TIM5->SR = 0;
    TIM5->CR1 = TIM_CR1_CEN;

    t0 = HAL_GetTick();
    while (n < LSI_SAMPLES && (uint32_t)(HAL_GetTick() - t0) < 50u) {
        if ((TIM5->SR & TIM_SR_CC4IF) != 0u) {
            uint32_t c = TIM5->CCR4;     /* reading CCR4 clears CC4IF */
            if (have_prev) {
                sum += c - prev;
                n++;
            }
            prev = c;
            have_prev = true;
        }
    }

    TIM5->CR1 = 0;
    TIM5->CCER = 0;
    TIM5->OR = 0;
    __HAL_RCC_TIM5_CLK_DISABLE();

    if (n != 0u && sum != 0u) {
        uint64_t hz = ((uint64_t)clk * LSI_EDGES * n + sum / 2u) / sum;
        if (hz >= LSI_MIN_HZ && hz <= LSI_MAX_HZ) {
            s_lsi_hz = (uint32_t)hz;
        }
    }
    return s_lsi_hz;
}

/* HAL_RTC_Init() does not touch the prescalers once the calendar is set
 * (for example after a reset with the backup domain kept), so they are
 * written here directly, following the reference manual (RM0090, RTC
 * initialization). */
bool clk_rtc_apply(void)
{
    uint32_t sync, t0;
    bool ok = true;

    if (s_lse_ok) {
        return true;
    }
    sync = (s_lsi_hz + (LSI_ASYNC_PREDIV + 1u) / 2u) / (LSI_ASYNC_PREDIV + 1u) - 1u;

    RTC->WPR = 0xCAu;                    /* unlock the RTC registers */
    RTC->WPR = 0x53u;
    RTC->ISR = 0xFFFFFFFFu;              /* set INIT (flags are write-0-to-clear) */
    t0 = HAL_GetTick();
    while ((RTC->ISR & RTC_ISR_INITF) == 0u) {
        if ((uint32_t)(HAL_GetTick() - t0) > RTC_TIMEOUT_MS) {
            ok = false;
            break;
        }
    }
    if (ok) {
        RTC->PRER = sync;                /* two separate writes, synchronous first */
        RTC->PRER |= LSI_ASYNC_PREDIV << RTC_PRER_PREDIV_A_Pos;
    }
    RTC->ISR &= ~RTC_ISR_INIT;

    if (ok) {                            /* wait until the calendar shadow registers are valid */
        RTC->ISR &= ~RTC_ISR_RSF;
        t0 = HAL_GetTick();
        while ((RTC->ISR & RTC_ISR_RSF) == 0u) {
            if ((uint32_t)(HAL_GetTick() - t0) > RTC_TIMEOUT_MS) {
                ok = false;
                break;
            }
        }
    }
    RTC->WPR = 0xFFu;                    /* lock again */
    return ok;
}
