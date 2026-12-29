#ifndef SI_TIMER_CLOCK_H
#define SI_TIMER_CLOCK_H

#include "kernel/interrupt.h"

INTERRUPT void timer_clock_irq(void);
/* Load the period of the timer. Returns the control word that starts it. */
unsigned timer_setup(void);
void timer_clock_start(void);
void timer_clock_delay(unsigned ticks);

/* Provided by cpu/br23/clock.c, which calls them around a change of the clock. */
void timer_clock_stop(void);
void timer_clock_restart(void);

#endif
