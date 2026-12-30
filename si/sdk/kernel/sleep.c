#include "kernel/sleep.h"
#include "driver/power.h"
#include "driver/cpu/br23/asm/wdt.h"
#include "kernel/idle.h"
#include "kernel/tick.h"
#include "kernel/timer.h"
#include "driver/cpu/br23/asm/power_interface.h"

_Static_assert(sizeof(struct lp_target) == 8 && offsetof(struct lp_target, is_idle) == 4,
               "low-power target");

static uint8_t otg_idle(void)
{
    return 1;
}

uint32_t sleep_timeout(void *context)
{
    (void)context;
    uint8_t idle = 1;
    const struct lp_target *target;
    list_for_each_lp_target(target)
    {
        /* Only the second answer counts. */
        target->is_idle();
        idle &= target->is_idle();
    }
    if (!idle)
        return 0;

    eSleepModeStatus state = eTaskConfirmSleepModeStatus();
    uint32_t ticks = xGetExpectedIdleTime();
    if (state == eAbortSleep)
        return 0;
    if (state == eNoTasksWaitingTimeout) {
        wdt_close();
        return POWER_FOREVER;
    }
    return ticks * TICK_US;
}

void vPortSuppressTicksAndSleep(TickType_t xExpectedIdleTime)
{
    /* The power manager queries its clients for the final timeout. */
    (void)xExpectedIdleTime;
    power_sleep();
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

REGISTER_LP_TARGET(otg_idle_target) = {"otg", otg_idle};
REGISTER_LP_TARGET(timer_idle_target) = {"hi_systimer", timer_high_idle};
