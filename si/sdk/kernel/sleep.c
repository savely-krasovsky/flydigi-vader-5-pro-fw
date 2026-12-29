#include "kernel/sleep.h"
#include "driver/power.h"
#include "kernel/idle.h"
#include "kernel/tick.h"
#include "kernel/timer.h"
#include "include_lib/driver/cpu/br23/asm/power_interface.h"

_Static_assert(sizeof(IdleTarget) == 8 && offsetof(IdleTarget, idle) == 4, "low-power target");

static uint8_t otg_idle(void)
{
    return 1;
}

static const char otg_name[] = "otg";
static const char high_timer_name[] = "hi_systimer";

uint32_t sleep_timeout(void *context)
{
    (void)context;
    uint8_t idle = 1;
    for (const IdleTarget *target = targets; target < idle_targets_end; ++target) {
        /* Only the second answer counts. */
        target->idle();
        idle &= target->idle();
    }
    if (!idle)
        return 0;

    SleepState state = idle_state();
    uint32_t ticks = idle_sleep_ticks();
    if (state == SLEEP_ABORT)
        return 0;
    if (state == SLEEP_INDEFINITE) {
        watchdog_set(0);
        return POWER_FOREVER;
    }
    return ticks * TICK_US;
}

static const PowerOps tick_ops = {
    .get_timeout = sleep_timeout,
    .suspend_post = tick_pause,
    .resume = tick_resume,
};

static ListHead *tick_client;

void sleep_register(void)
{
    tick_client = power_add_system_client(NULL, &tick_ops);
}

REGISTER_IDLE_TARGET(otg_idle_target) = {otg_name, otg_idle};
REGISTER_IDLE_TARGET(timer_idle_target) = {high_timer_name, timer_high_idle};
