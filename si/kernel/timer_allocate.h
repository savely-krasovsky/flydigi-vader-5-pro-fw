#ifndef SI_TIMER_ALLOCATE_H
#define SI_TIMER_ALLOCATE_H

#include "kernel/heap.h"
#include "kernel/task_config.h"
#include "kernel/timer_clock_state.h"
#include "kernel/timer_list.h"

extern Timer timer_pool[2];

/* A timer can be created from a callback in interrupt context. Reserve
 * a slot under the interrupt mask, then fill in the unlinked record. */
static inline bool timer_reserve(Timer **result)
{
    interrupt_lock();
    for (unsigned i = 0; i < sizeof timer_pool / sizeof *timer_pool; i++) {
        if (!timer_pool[i].allocated) {
            timer_pool[i].allocated = 1;
            interrupt_unlock();
            *result = &timer_pool[i];
            return true;
        }
    }
    interrupt_unlock();
    return false;
}

static inline void timer_assign_owner(Timer *timer, TimerCallback callback)
{
    timer->task = task_current_name();
    if (!timer->task)
        timer->task = core_name;
    /* On wrap, start with the low half of the callback address. The
     * caller still resolves collisions against the selected list. */
    uint16_t id = ++timer_clock.next_id;
    if (!id)
        id = (uint16_t)(uintptr_t)callback;
    timer->id = id;
}

#endif
