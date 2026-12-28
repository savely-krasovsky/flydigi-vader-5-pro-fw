#ifndef SI_SLEEP_SOURCE_H
#define SI_SLEEP_SOURCE_H

#include <stdbool.h>

/* The clock of the PMU, in PowerState.source. */
enum { RC = 0, LOW_SPEED_XTAL = 1, SYSTEM_XTAL = 2 };

/* Program the oscillator, at startup or after a request to change it. */
void select_sleep_clock(bool startup);

#endif
