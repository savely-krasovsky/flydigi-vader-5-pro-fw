#ifndef SI_KERNEL_TIMER_STATE_H
#define SI_KERNEL_TIMER_STATE_H

#include "base/list.h"
#include "system/os/os_api.h"
#include <stdint.h>

typedef struct {
    ListHead high, normal, user;
} TimerQueues;

extern TimerQueues timer_queues;
/* AC63 2.4 omits the Soundbox hardware tick from jiffies.h. */
extern volatile unsigned long usr_jiffies; // NOLINT(readability-redundant-declaration)

typedef struct {
    volatile uint16_t next_id;
    OS_SEM ready;
    uint32_t prescaler;
    uint32_t period;
    volatile uint32_t countdown;
    volatile uint32_t centiseconds;
    volatile uint32_t subsecond;
} TimerClock;

extern TimerClock timer_clock;

#endif
