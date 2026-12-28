#ifndef SI_KERNEL_TIMER_CLOCK_STATE_H
#define SI_KERNEL_TIMER_CLOCK_STATE_H

#include "kernel/semaphore.h"

typedef struct {
    volatile uint16_t next_id;
    Semaphore ready;
    uint32_t prescaler;
    uint32_t period;
    volatile uint32_t countdown;
    volatile uint32_t centiseconds;
    volatile uint32_t subsecond;
} TimerClock;

extern TimerClock timer_clock;

#endif
