#include "system/sleep.h"
#include "driver/power_client.h"
#include "reconstruction/ram.h"
#include "system/idle.h"
#include "system/tick.h"
#include "system/timer.h"

_Static_assert(sizeof(IdleTarget) == 8 && offsetof(IdleTarget, idle) == 4, "low-power target");

static uint8_t usb_idle(void)
{
    return controller.usb_idle;
}

static uint8_t otg_idle(void)
{
    return 1;
}

static const char usb_name[] = "usb";
static const char otg_name[] = "otg";
static const char high_timer_name[] = "hi_systimer";

extern const IdleTarget targets[], idle_targets_end[];

uint32_t sleep_timeout(void *context)
{
    (void)context;
    uint8_t idle = 1;
    for (const IdleTarget *target = targets; target < idle_targets_end; ++target) {
        /* SI polls each target twice and uses only the second result. */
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
    return ticks * (1000000 / TICKS_PER_SECOND);
}

static const PowerOps tick_ops = {
    .timeout = sleep_timeout,
    .suspend = tick_pause,
    .resume = tick_resume,
};

static ListHead *tick_client;

void sleep_register(void)
{
    tick_client = power_client_add(&power.system, NULL, &tick_ops);
}

REGISTER_LP_TARGET(usb_idle_target) = {usb_name, usb_idle};
REGISTER_LP_TARGET(otg_idle_target) = {otg_name, otg_idle};
REGISTER_LP_TARGET(timer_idle_target) = {high_timer_name, timer_high_idle};
