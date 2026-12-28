#ifndef SI_KERNEL_TIMER_QUEUES_H
#define SI_KERNEL_TIMER_QUEUES_H

#include "base/list.h"
#include <stdint.h>

typedef struct {
    ListHead high, normal, user;
} TimerQueues;

extern TimerQueues timer_queues;
/* The normal timers count the ticks of the scheduler, the other two queues
 * those of the hardware timer. */
extern volatile uint32_t jiffies, high_ticks;

#endif
