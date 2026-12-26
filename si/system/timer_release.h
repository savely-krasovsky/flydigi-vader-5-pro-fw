#ifndef SI_TIMER_RELEASE_H
#define SI_TIMER_RELEASE_H

#include "system/timer_list.h"
#include "system/heap.h"

static inline void timer_release(Timer *timer)
{
    interrupt_lock();
    timer_unlink(&timer->link);
    bool pooled = timer_release_slot(timer);
    interrupt_unlock();
    if (!pooled)
        free(timer);
}

#endif
