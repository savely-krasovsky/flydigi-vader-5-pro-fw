#ifndef SI_SLOT_TIMER_H
#define SI_SLOT_TIMER_H

#include "bluetooth/baseband.h"
#include "kernel/interrupt.h"

enum { TIMER_ACK = 8, TIMER_PENDING = 16, RELEASE_ON_FIRE = 1 };

uint8_t slot_timer_allocate(void);
void slot_timer_release(uint8_t index);
void slot_timer_disable(uint8_t index);
void slot_timer_schedule(uint8_t index, SlotCallback callback, void *context, uint32_t delay,
                         uint32_t start);
void slot_timer_set(uint8_t index, SlotCallback callback, void *context, uint32_t delay);
void slot_timer_reset(uint8_t index, uint32_t delay);

/* A callback can replace its timer. Only the tag still present on return
 * tells the caller to release the slot. */
static inline bool slot_timer_fire(unsigned index)
{
    SlotTimer *timer = &baseband.timers[index];
    if (!timer->handler)
        return false;
    SlotCallback callback = (SlotCallback)((uintptr_t)timer->handler & ~(uintptr_t)RELEASE_ON_FIRE);
    callback(timer->context);
    return (uintptr_t)timer->handler & RELEASE_ON_FIRE;
}

#endif
