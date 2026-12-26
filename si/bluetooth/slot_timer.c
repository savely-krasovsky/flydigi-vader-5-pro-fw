#include "bluetooth/slot_timer.h"
#include "bluetooth/classic_clock.h"
#include "driver/br23.h"
#include "system/fault.h"

uint32_t classic_clock(void)
{
    BT_CLOCK_LATCH = 1;
    while (BT_CLOCK_LATCH) {
    }
    return BT_NATIVE_CLOCK;
}

uint32_t classic_bit_clock(void)
{
    return BT_BIT_CLOCK;
}

void slot_timer_release(uint8_t index)
{
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control &= ~(1u << index);
    BT_SLOT_TIMERS->deadline[index].clock = 0;
    baseband.timers_used &= ~(1u << index);
}

void slot_timer_schedule(uint8_t index, SlotCallback callback, void *context, uint32_t delay,
                         uint32_t start)
{
    baseband.timers[index].context = context;
    baseband.timers[index].handler = (uintptr_t)callback;
    BT_SLOT_TIMERS->deadline[index].clock = start + delay;
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control |= 1u << index;
}

void slot_timer_set(uint8_t index, SlotCallback callback, void *context, uint32_t delay)
{
    slot_timer_schedule(index, callback, context, delay, classic_clock());
}

void slot_timer_reset(uint8_t index, uint32_t delay)
{
    BT_SLOT_TIMERS->deadline[index].clock = classic_clock() + delay;
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control |= 1u << index;
}

uint8_t slot_timer_allocate(void)
{
    for (int index = 0; index < CLASSIC_TIMERS; ++index) {
        if (!(baseband.timers_used & (1 << index))) {
            baseband.timers_used |= 1 << index;
            return index;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}
