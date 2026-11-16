/*
 * Entropy source for mbedTLS: the STM32F4 true random number generator.
 * Needs the 48 MHz PLL output (PLLQ = 7 with the 336 MHz VCO), which the
 * CubeMX clock configuration already provides.
 */
#include <stddef.h>
#include "main.h"
#include "mbedtls/entropy_poll.h"

static void rng_start(void)
{
    if (!(RCC->AHB2ENR & RCC_AHB2ENR_RNGEN)) {
        RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
        (void)RCC->AHB2ENR;
    }
    if (!(RNG->CR & RNG_CR_RNGEN)) {
        RNG->CR |= RNG_CR_RNGEN;
    }
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    size_t n = 0;
    (void)data;

    rng_start();
    while (n < len) {
        uint32_t t0 = HAL_GetTick(), v;
        while (!(RNG->SR & RNG_SR_DRDY)) {
            if (RNG->SR & (RNG_SR_SECS | RNG_SR_CECS)) {     /* seed or clock error: restart */
                RNG->SR = 0;
                RNG->CR &= ~RNG_CR_RNGEN;
                RNG->CR |= RNG_CR_RNGEN;
            }
            if ((uint32_t)(HAL_GetTick() - t0) > 10u) {
                *olen = n;
                return n > 0 ? 0 : -1;
            }
        }
        v = RNG->DR;
        for (unsigned i = 0; i < 4u && n < len; i++) {
            output[n++] = (unsigned char)(v >> (8u * i));
        }
    }
    *olen = n;
    return 0;
}
