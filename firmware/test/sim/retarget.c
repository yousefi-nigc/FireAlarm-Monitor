/* printf output for the uVision simulator test build: ITM port 0 if enabled. */
#include <stdio.h>

#define ITM_PORT0_U32 (*(volatile unsigned int *)0xE0000000u)
#define ITM_PORT0_U8  (*(volatile unsigned char *)0xE0000000u)
#define ITM_TER       (*(volatile unsigned int *)0xE0000E00u)

int fputc(int c, FILE *f)
{
    (void)f;
    if (ITM_TER & 1u) {
        while (ITM_PORT0_U32 == 0u) { }
        ITM_PORT0_U8 = (unsigned char)c;
    }
    return c;
}

/* Breakpoint target for the debug script. */
__attribute__((noinline, used)) void test_finished(void)
{
    __asm volatile ("nop");
}
