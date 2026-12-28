#include "driver/power.h"
#include "kernel/heap.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/power_state.h"
#include "driver/regulator_sleep.h"
#include "driver/shutdown.h"
#include "driver/sleep_clock.h"
#include "driver/sleep_source.h"
#include "driver/sleep_timer.h"
#include "driver/standby.h"
#include "driver/wake_timer.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"

PowerState power;

void watchdog_command(uint8_t mask)
{
    p33_or(P3_WDT_CON, mask);
}

void watchdog_feed(void)
{
    watchdog_command(1u << 6);
}

void watchdog_set(uint8_t value)
{
    p33_write(P3_WDT_CON, value);
}

uint32_t power_timeout(ListHead *head)
{
    uint32_t limit = UINT32_MAX;
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        uint32_t usec = UINT32_MAX;
        if (client->ops && client->ops->timeout) {
            usec = client->ops->timeout(client->context);
            if (!usec)
                return 0;
        }
        if (limit > usec)
            limit = usec;
    }
    return limit == UINT32_MAX ? 0 : limit;
}

static void system_sleep(void)
{
    uint32_t timeout = power_timeout(&power.system);
    if (!timeout)
        return;
    if (sleep_timer_active(0)) {
        uint32_t remaining = sleep_timer_remaining();
        /* The client timer may expire during the two counter reads. */
        if (!sleep_timer_active(0) || remaining <= power.minimum)
            return;
    } else if (power.clients.next != &power.clients) {
        return;
    }

    bool programmed = sleep_timer_set(P3_LP_RSC10, timeout);
    p33_or(P3_LP_TMR1_CON, 1);
    if (timeout != POWER_FOREVER) {
        p33_write(P3_PMU_CON4, TIMER_SYSTEM);
        PMU_CONTROL |= 1u << 4;
    }
    if (!programmed)
        return;

    uint32_t duration = sleep_timer_period(P3_LP_PRD10);
    power.duration = duration;
    power_suspend(&power.system, duration);
    uint8_t level = p33_read(P3_ANA_CON9) & 15;
    if (level < 12)
        p33_update(P3_ANA_CON9, 0, 4, 12);
    rc_timer_enable(false);
    if (power.enter)
        power.enter(1);
    power_io_save();
    if (power.enter)
        power.enter(2);

    regulator_suspend();
    standby_enter();
    regulator_resume();
    power_io_restore();
    if (power.exit)
        power.exit(duration);
    rc_timer_enable(true);
    if (power.reset_on_wake)
        power_reset();

    uint8_t wake = wake_sources();
    if (sleep_timer_active(1)) {
        /* On early wake the board saw the planned duration, but the
         * scheduler only advances by the elapsed time. */
        power.duration = sleep_timer_elapsed(TIMER_SYSTEM);
        power_resume(power.duration);
        p33_and(P3_LP_TMR1_CON, 0xfe);
        p33_or(P3_LP_TMR1_CON, 1u << 6);
        p33_or(P3_LP_TMR1_CON, 1u << 4);
    } else {
        power_resume(duration);
    }
    if (wake & 2)
        sleep_timer_rearm();
    p33_update(P3_ANA_CON9, 0, 4, level);
}

void power_sleep(void)
{
    critical_enter();
    if (!tick_is_paused()) {
        power.duration = 0;
        if ((power.flags & 4) && power.system.next != &power.system) {
            critical_enter();
            system_sleep();
            interrupt_unlock();
        }
    }
    interrupt_unlock();
}

void power_request_sleep(void)
{
    if (power.defer_sleep) {
        power.suspended = 1;
        return;
    }
    if (!(power.flags & 4) || power.clients.next == &power.clients)
        return;

    critical_enter();
    uint32_t timeout = power_timeout(&power.clients);
    if (!power.source)
        rc_calibrate();
    if (timeout > power.overhead_us + 1) {
        if (power.active_source != power.source)
            select_sleep_clock(false);
        /* Reprogramming a live counter is fatal in the original driver. */
        if (sleep_timer_active(0))
            for (;;) {
            }
        bool programmed = sleep_timer_set(P3_LP_RSC00, timeout);
        p33_write(P3_PMU_CON4, 1u << 5);
        if (programmed) {
            power.client_duration = sleep_timer_period(P3_LP_PRD00);
            power_suspend(&power.clients, power.client_duration);
        }
    }
    interrupt_unlock();
}

/* Publish each client after installing the callbacks and their context.
 * The reset request may return after an allocation failure. */
static ListHead *add(ListHead *head, void *context, const PowerOps *ops)
{
    PowerClient *client = malloc(sizeof *client);
    if (!client) {
        power_reset();
        return NULL;
    }
    client->ops = ops;
    client->context = context;
    return list_add_tail(&client->link, head);
}

ListHead *power_add_client(void *context, const PowerOps *ops)
{
    return add(&power.clients, context, ops);
}

ListHead *power_add_system_client(void *context, const PowerOps *ops)
{
    return add(&power.system, context, ops);
}

void power_set_board(void (*enter)(unsigned stage), void (*exit)(uint32_t usec),
                     void (*power_off)(void))
{
    power.enter = enter;
    power.exit = exit;
    power.power_off = power_off;
    power.off_mode = 0;
}

uint8_t power_source(void)
{
    return power.source;
}

void power_set_source(uint8_t source)
{
    power.source = source;
}

uint8_t power_sleep_clock(void)
{
    return power.sleep_clock;
}

void power_start(void)
{
    power.flags = 0;
    power.sleep_clock = SYSTEM_XTAL;
    power.startup_us = 0;
    power.weak_level = 4;
    power.source = SYSTEM_XTAL;
    power.active_source = SYSTEM_XTAL;
    power.oscillator_hz = 24000000;
    select_sleep_clock(true);

    p33_write(P3_WLDO12_AUTO, 0xa0);
    p33_and(P3_VLD_KEEP, 0xfb);
    p33_update(P3_ANA_CON5, 0, 3, 6);
    p33_update(P3_ANA_CON5, 4, 2, 2);
    p33_read(P3_ANA_CON5);
    p33_read(P3_ANA_CON5);
    p33_or(P3_ANA_CON0, 0x80);
    p33_update(P3_ANA_KEEP, 0, 6, 0);
    p33_or(P3_ANA_CON2, 0x40);
    p33_and(P3_VLD_KEEP, 0xdf);
    p33_and(P3_ANA_CON1, 0xf7);
    standby_override(false);
    sleep_timer_start();
}

/* Wake acknowledgements remain callable while flash is suspended. */
#pragma code_seg(".ram_code.power")

void power_cancel_sleep(void)
{
    power.suspended = 0;
}
