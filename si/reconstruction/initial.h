#ifndef SI_INITIAL_H
#define SI_INITIAL_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t startup_slot, activity_timer, le_signal_id;
    uint16_t main_version;
    volatile uint32_t jiffies, high_ticks;
} RuntimeState;

_Static_assert(sizeof(RuntimeState) == 16 && offsetof(RuntimeState, main_version) == 4 &&
                   offsetof(RuntimeState, jiffies) == 8 && offsetof(RuntimeState, high_ticks) == 12,
               "Initialized counters");

extern RuntimeState runtime;

#endif
