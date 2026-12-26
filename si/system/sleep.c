#include "system/sleep.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/idle.h"
#include "system/tick.h"
#include "system/timer.h"

typedef struct {
    const char *name;
    uint8_t (*idle)(void);
} IdleTarget;

_Static_assert(sizeof(IdleTarget) == 8, "low-power target");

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

static const IdleTarget targets[] = {
    {usb_name, usb_idle}, {otg_name, otg_idle}, {high_timer_name, timer_high_idle}};

uint32_t sleep_timeout(void *context)
{
    (void)context;
    uint8_t idle = 1;
    for (unsigned i = 0; i < sizeof targets / sizeof *targets; i++) {
        /* SI polls each target twice and uses only the second result. */
        targets[i].idle();
        idle &= targets[i].idle();
    }
    if (!idle)
        return 0;

    SleepState state = idle_state();
    uint32_t ticks = idle_ticks();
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

static PowerClient *tick_client;

void sleep_register(void)
{
    PowerClient *client = malloc(sizeof *client);
    if (client) {
        client->ops = &tick_ops;
        client->context = NULL;
        list_add_tail(&client->link, &power.system);
    } else {
        p33_reset();
    }
    tick_client = client;
}
