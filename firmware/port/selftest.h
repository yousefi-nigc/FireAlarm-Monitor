/*
 * Hardware self-test for board bring-up and installation.
 * Hold the Factory button while powering up: the board tests every part,
 * prints PASS/FAIL on the debug UART (115200 8N1) and then shows the inputs
 * live. It never starts the normal application in this mode.
 */
#ifndef SELFTEST_H
#define SELFTEST_H

#include <stdbool.h>

bool selftest_requested(void);   /* button held for 1 s at power-up */
void selftest_run(void);         /* does not return */

#endif /* SELFTEST_H */
