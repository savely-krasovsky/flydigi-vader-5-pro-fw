#include "bluetooth/classic_sleep.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/slot_timer.h"
#include "system/fault.h"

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
    /* BR23 reuses the low byte of the aligned control address (0x1c0000)
     * for the initially clear expiry flag. */
    _Static_assert((BT_CONTROL_BASE & 0xff) == 0, "BT control alignment");
    uintptr_t control = BT_CONTROL_BASE;
    __asm__ volatile("" : "+r"(control));
    uint8_t expired = (uint8_t)control;

    /* Keep the hardware slot index separate from the callback cursor. */
    for (unsigned slot = 0, timer = 0; slot != CLASSIC_TIMERS; ++slot, ++timer) {
        __asm__ volatile("" : "+r"(slot));
        unsigned mask = 1u << slot;
        /* The radio polls enable again before dispatch. An inactive slot
         * inherits the previous expiry test until the next enabled one. */
        if (BT_SLOT_TIMERS->control & mask) {
            uint16_t deadline = BT_SLOT_TIMERS->deadline[slot].low;
            expired = 0;
            if (now > deadline) {
                if (now - deadline < 0x7fff)
                    expired = 1;
            } else if (deadline - now >= 0x8000)
                expired = 1;
        }
        if (expired && (BT_SLOT_TIMERS->control & mask)) {
            BT_SLOT_TIMERS->control |= 1u << (slot + TIMER_ACK);
            BT_SLOT_TIMERS->control &= ~mask;
            if (slot_timer_fire(timer))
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
