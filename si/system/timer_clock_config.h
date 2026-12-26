#ifndef SI_TIMER_CLOCK_CONFIG_H
#define SI_TIMER_CLOCK_CONFIG_H

#include "driver/br23.h"
#include "driver/clock_lookup.h"
#include "reconstruction/ram.h"
#include "system/timer.h"
#include "system/interrupt.h"

INTERRUPT void timer_clock_irq(void);

static inline unsigned timer_setup(void)
{
    /* The hardware search excludes both endpoints. If all divisors
     * miss, the counter retains the last period and index becomes 16. */
    enum { MIN_COUNT = 0x100, MAX_COUNT = 0x7fff };
    unsigned period;
    uint8_t index;
    for (index = 0; index < sizeof catalog.timer_divisors / sizeof *catalog.timer_divisors;
         index++) {
        unsigned cycles = clock_lookup(catalog.literals.timer_clock_name) / 1000 * HIGH_TICK_MS;
        period = cycles / catalog.timer_divisors[index];
        if (period > MIN_COUNT && period < MAX_COUNT)
            break;
    }
    controller.timer_prescaler = index;
    controller.timer_period = period;
    TIMER1->count = 0;
    TIMER1->period = period;
    return (index << 4) | 9;
}

#endif
