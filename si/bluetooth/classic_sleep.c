#include "bluetooth/classic_sleep.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/slot_timer.h"
#include "kernel/fault.h"

enum {
    SLOT_INTERRUPT = 2,
    WAKE_INTERRUPT = 4,
    CLEAR_SLOT = 1 << 9,
    REQUEST_SLEEP = 1 << 10,
    SLEEP_READY = 1 << 12,
    RESUME_CLOCK = 8,
};

static void classic_sleep_prepare(void *context)
{
    (void)context;
    BT_CONTROL |= REQUEST_SLEEP;
    BT_COMMON_CONTROL |= REQUEST_SLEEP;
    BT_INTERRUPT_MASK |= WAKE_INTERRUPT;
    BT_SLEEP_CONTROL |= 0x80000004;
}

static void classic_sleep_suspend(void *context, uint32_t usec)
{
    (void)context;
    (void)usec;
    while (!(BT_COMMON_CONTROL & SLEEP_READY)) {
    }
    BT_INTERRUPT_MASK &= ~SLOT_INTERRUPT;
    BT_INTERRUPT_CLEAR |= CLEAR_SLOT;
    while (BT_PHASE & BT_PHASE_BUSY) {
    }
    BT_SLEEP_CONTROL &= ~RESUME_CLOCK;
}

static void classic_sleep_resume(void *context, uint32_t usec)
{
    (void)context;
    if (!usec) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    uint32_t elapsed = radio_elapsed(usec);
    /* Avoid restoring on the last microsecond of either half-slot. */
    unsigned phase = elapsed % BT_SLOT_US;
    if (phase == 624 || phase == 311)
        --elapsed;
    BT_CLOCK_ADJUST = 0x80000000 | ((elapsed / BT_SLOT_US & 0x7fffff) << 1);
    BT_PHASE_ADJUST = elapsed % BT_SLOT_US;
}

static void classic_sleep_finish(void *context, uint32_t usec)
{
    (void)context;
    (void)usec;
    while (!(BT_INTERRUPT_STATUS & WAKE_INTERRUPT)) {
    }
    BT_WAKE_CONTROL |= 2;
    BT_COMMON_CONTROL |= REQUEST_SLEEP;
    BT_SLEEP_CONTROL |= RESUME_CLOCK;
    radio_schedule_enable(false);
    BT_INTERRUPT_MASK |= SLOT_INTERRUPT;
    BT_CONTROL |= 0x80000000;
    while (BT_SLEEP_CONTROL & RESUME_CLOCK) {
    }

    uint16_t now = classic_clock();
    bool expired = false;

    for (unsigned slot = 0; slot != CLASSIC_TIMERS; ++slot) {
        unsigned mask = 1u << slot;
        /* The radio polls enable again before dispatch. An inactive slot
         * inherits the previous expiry test until the next enabled one. */
        if (BT_SLOT_TIMERS->control & mask) {
            uint16_t deadline = BT_SLOT_TIMERS->deadline[slot].low;
            expired = false;
            if (now > deadline) {
                if (now - deadline < 0x7fff)
                    expired = true;
            } else if (deadline - now >= 0x8000)
                expired = true;
        }
        if (expired && (BT_SLOT_TIMERS->control & mask)) {
            BT_SLOT_TIMERS->control |= 1u << (slot + TIMER_ACK);
            BT_SLOT_TIMERS->control &= ~mask;
            if (slot_timer_fire(slot))
                baseband.timers_used &= ~mask;
        }
    }
}

const PowerOps classic_power_ops = {
    .name = "edr",
    .timeout = classic_sleep_timeout,
    .prepare = classic_sleep_prepare,
    .suspend = classic_sleep_suspend,
    .resume = classic_sleep_resume,
    .finish = classic_sleep_finish,
};
