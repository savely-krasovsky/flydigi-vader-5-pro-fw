#ifndef SI_SLEEP_CLOCK_H
#define SI_SLEEP_CLOCK_H

#include "kernel/interrupt.h"
#include <stdbool.h>
#include <stdint.h>

/* The PMU counts the system crystal divided by 64. */
enum { XTAL_DIVIDER_SHIFT = 6 };

/* JL_LRCT->CON */
enum { RC_COUNT_ENABLE = 1u << 0 };

void sleep_clock_set(uint32_t hz);
void rc_calibrate(void);
void rc_timer_enable(bool enable);
INTERRUPT void rc_timer_irq(void);

#endif
