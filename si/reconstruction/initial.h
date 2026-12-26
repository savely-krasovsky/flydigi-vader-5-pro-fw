#ifndef SI_INITIAL_H
#define SI_INITIAL_H

#include "base/list.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    ListHead high, normal, user;
} TimerQueues;

_Static_assert(sizeof(TimerQueues) == 24 && offsetof(TimerQueues, normal) == 8 &&
                   offsetof(TimerQueues, user) == 16,
               "timer queues");

typedef struct {
    uint8_t startup_slot, activity_timer, le_signal_id;
    uint16_t main_version;
    volatile uint32_t jiffies, high_ticks;
    TimerQueues timers;
} RuntimeState;

_Static_assert(sizeof(RuntimeState) == 40 && offsetof(RuntimeState, main_version) == 4 &&
                   offsetof(RuntimeState, jiffies) == 8 &&
                   offsetof(RuntimeState, high_ticks) == 12 && offsetof(RuntimeState, timers) == 16,
               "Initialized counters");

extern RuntimeState runtime;

#endif
