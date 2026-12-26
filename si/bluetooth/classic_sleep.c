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

void classic_request_sleep(uint32_t delay)
{
    enum { CLOCK_WRAP = 1 << 27 };
    if (baseband.power.state & 1)
        return;
    uint32_t end = classic_clock() + delay;
    baseband.power.deadline = end > CLOCK_WRAP ? end - CLOCK_WRAP : end;
    power_request_sleep();
}

static uint32_t classic_sleep_timeout(void *context)
{
    ClassicPower *client = context;
    uint32_t now = classic_clock();
    if (!baseband.power.deadline)
        return 0;
    uint32_t deadline = client->deadline;
    if (!classic_clock_ahead(deadline, now))
        return 0;
    /* Only the ordering test accounts for the native clock wrapping. */
    return (deadline >= now ? deadline - now : now - deadline) * BT_SLOT_US;
}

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

static bool timer_elapsed(uint16_t now, uint16_t deadline)
{
    if (now > deadline)
        return now - deadline < 0x7fff;
    return deadline - now >= 0x8000;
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
    for (unsigned i = 0; i < CLASSIC_TIMERS; ++i) {
        unsigned mask = 1u << i;
        /* The radio polls enable again before dispatch. An inactive slot
         * inherits the previous expiry test until the next enabled one. */
        if (BT_SLOT_TIMERS->control & mask)
            expired = timer_elapsed(now, BT_SLOT_TIMERS->deadline[i].low);
        if (expired && (BT_SLOT_TIMERS->control & mask)) {
            BT_SLOT_TIMERS->control |= mask << TIMER_ACK;
            BT_SLOT_TIMERS->control &= ~mask;
            if (slot_timer_fire(i))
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
