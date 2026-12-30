#ifndef SI_KERNEL_TIMER_STATE_H
#define SI_KERNEL_TIMER_STATE_H

#include "base/list.h"
#include "kernel/semaphore.h"
#include <stdint.h>

typedef struct {
    ListHead high, normal, user;
} TimerQueues;

extern TimerQueues timer_queues;
/* The normal timers count the ticks of the scheduler, the other two queues
 * those of the hardware timer. */
extern volatile uint32_t jiffies, usr_jiffies;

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
