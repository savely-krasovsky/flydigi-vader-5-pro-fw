#ifndef SI_TIMER_CLOCK_CONFIG_H
#define SI_TIMER_CLOCK_CONFIG_H

#include "driver/br23.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"

INTERRUPT void timer_clock_irq(void);
extern const unsigned timer_divisors[16];
/* Load the period of the timer. Returns the control word that starts it. */
unsigned timer_setup(void);

#endif
