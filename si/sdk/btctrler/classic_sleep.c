#include "btctrler/classic_sleep.h"
#include "btctrler/classic_port.h"
#include "btctrler/radio_control.h"
#include "btctrler/radio_idle.h"
#include "btctrler/radio_sleep.h"
#include "btctrler/slot_timer.h"
#include "btctrler/slots.h"
#include "kernel/fault.h"
#include "include_lib/driver/cpu/br23/asm/power_interface.h"

/* BT_SLEEP_CONTROL */
enum { SLEEP_RESUME_CLOCK = 1 << 3 };
/* Written before each sleep. What the two bits do separately is unknown. */
#define SLEEP_PREPARE 0x80000004u

/* BT_CLOCK_ADJUST: the slept slots start at bit 1, above the half slot. */
#define CLOCK_ADJUST_START (1u << 31)
enum { CLOCK_ADJUST_SLOTS = 0x7fffff };

/* BT_WAKE_CONTROL. Set after each sleep. Unknown. */
enum { WAKE_BIT_1 = 1 << 1 };

static void classic_sleep_prepare(void *context)
{
    (void)context;
    BT_CONTROL |= CONTROL_REQUEST_SLEEP;
    BT_COMMON_CONTROL |= COMMON_BIT_10;
    BT_INTERRUPT_MASK |= BT_WOKEN;
    BT_SLEEP_CONTROL |= SLEEP_PREPARE;
}

static void classic_sleep_suspend(void *context, uint32_t usec)
{
    (void)context;
    (void)usec;
    while (!(BT_COMMON_CONTROL & COMMON_SLEEP_READY)) {
    }
    BT_INTERRUPT_MASK &= ~BT_FRAME_RECEIVED;
    BT_INTERRUPT_CLEAR |= BT_DISCOVERY_ALARM;
    while (BT_PHASE & BT_PHASE_BUSY) {
    }
    BT_SLEEP_CONTROL &= ~SLEEP_RESUME_CLOCK;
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
    if (phase == BT_SLOT_US - 1 || phase == BT_SLOT_US / 2 - 1)
        --elapsed;
    BT_CLOCK_ADJUST = CLOCK_ADJUST_START | ((elapsed / BT_SLOT_US & CLOCK_ADJUST_SLOTS) << 1);
    BT_PHASE_ADJUST = elapsed % BT_SLOT_US;
}

/* The timers compare the low half of the clock, which can wrap in between. */
static bool deadline_passed(uint16_t now, uint16_t deadline)
{
    if (now > deadline)
        return now - deadline < INT16_MAX;
    return deadline - now > INT16_MAX;
}

/* Run the slot timers that expired while the clock was stopped. */
static void fire_expired_timers(void)
{
    uint16_t now = classic_clock();
    bool expired = false;

    for (unsigned slot = 0; slot != CLASSIC_TIMERS; ++slot) {
        unsigned mask = 1u << slot;
        /* The radio polls enable again before dispatch. An inactive slot
         * inherits the previous expiry test until the next enabled one. */
        if (BT_SLOT_TIMERS->control & mask)
            expired = deadline_passed(now, BT_SLOT_TIMERS->deadline[slot].low);
        if (expired && (BT_SLOT_TIMERS->control & mask)) {
            BT_SLOT_TIMERS->control |= 1u << (slot + TIMER_ACK);
            BT_SLOT_TIMERS->control &= ~mask;
            if (slot_timer_fire(slot))
                baseband.timers_used &= ~mask;
        }
    }
}

static void classic_sleep_finish(void *context, uint32_t usec)
{
    (void)context;
    (void)usec;
    while (!(BT_INTERRUPT_STATUS & BT_WOKEN)) {
    }
    BT_WAKE_CONTROL |= WAKE_BIT_1;
    BT_COMMON_CONTROL |= COMMON_BIT_10;
    BT_SLEEP_CONTROL |= SLEEP_RESUME_CLOCK;
    radio_schedule_enable(false);
    BT_INTERRUPT_MASK |= BT_FRAME_RECEIVED;
    BT_CONTROL |= CONTROL_UPDATE;
    while (BT_SLEEP_CONTROL & SLEEP_RESUME_CLOCK) {
    }
    fire_expired_timers();
}

const PowerOps classic_power_ops = {
    .name = "edr",
    .get_timeout = classic_sleep_timeout,
    .suspend_probe = classic_sleep_prepare,
    .suspend_post = classic_sleep_suspend,
    .resume = classic_sleep_resume,
    .resume_post = classic_sleep_finish,
};
