#include "driver/power.h"
#include "driver/p33.h"
#include "driver/br23.h"
#include "driver/regulator.h"
#include "driver/sfc.h"
#include "driver/sleep_clock.h"
#include "driver/sleep_timer.h"
#include "driver/standby.h"
#include "driver/wakeup.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include "system/tick.h"

PowerState power;

/* The two watchdog entry points share a short branch in flash. */
#pragma code_seg(".text.power.watchdog")

void watchdog_command(uint8_t mask)
{
    p33_or(P3_WDT_CON, mask);
}

void watchdog_feed(void)
{
    watchdog_command(1u << 6);
}

#pragma code_seg()

void watchdog_set(uint8_t value)
{
    p33_write(P3_WDT_CON, value);
}

ListHead *power_client_register(ListHead *head, void *context, const PowerOps *ops)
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

void power_suspend(ListHead *head, uint32_t usec)
{
    /* Every client gets to prepare before any clocks are suspended. */
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        if (client->ops && client->ops->prepare)
            client->ops->prepare(client->context);
    }
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        if (client->ops && client->ops->suspend)
            client->ops->suspend(client->context, usec);
    }
}

void power_resume(uint32_t usec)
{
    power.suspended = 0;
    ListHead *link = power.system.next;
    while (link != &power.system) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops)
            client->ops->resume(client->context, usec);
    }
}

void power_resume_clients(uint32_t usec)
{
    power.suspended = 0;
    /* Clients can remove themselves in a callback. Resume all of them
     * before running any of the second-stage callbacks. */
    ListHead *link = power.clients.next;
    while (link != &power.clients) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops && client->ops->resume)
            client->ops->resume(client->context, usec);
    }
    link = power.clients.next;
    while (link != &power.clients) {
        PowerClient *client = (PowerClient *)link;
        link = link->next;
        if (client->ops && client->ops->finish)
            client->ops->finish(client->context, usec);
    }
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
    if (!tick_paused) {
        power.duration = 0;
        if ((power.flags & 4) && power.system.next != &power.system) {
            critical_enter();
            system_sleep();
            interrupt_unlock();
        }
    }
    interrupt_unlock();
}

enum { RC = 0, LOW_SPEED_XTAL = 1, SYSTEM_XTAL = 2 };

static void rc_start(void)
{
    p33_write(P3_LRC_CON0, 0x41);
    p33_write(P3_LRC_CON1, 0x3e);
    controller.rc_enabled = 1;
    controller.rc_source = 1;
    controller.rc_average = 1;
    if (!(RC_CONTROL & 1))
        rc_timer_enable(true);
    interrupt_register(IRQ_RC_TIMER, 2, rc_timer_irq);
    controller.rc_ready = rc_calibrate;
}

static void select_sleep_clock(bool startup)
{
    uint32_t hz = 0;
    if (power.source == RC)
        hz = controller.rc_frequency;
    else if (power.source == SYSTEM_XTAL)
        hz = power.oscillator_hz;
    power.active_source = power.source;
    sleep_clock_set(hz);
    if (startup)
        flash_route();
    if (power.source == SYSTEM_XTAL)
        power.frequency >>= 6;
    if (startup) {
        power.delay_scale = 192;
        power.shunt = 0;
    }

    p33_write(P3_PMU_CON0, 9);
    if (startup) {
        PMU_CONTROL &= ~(1u << 8);
        PMU_CONTROL |= 1u << 13;
        PMU_CONTROL &= ~(1u << 12);
        PMU_CONTROL |= 1u << 10;
        PMU_CONTROL |= 1u << 15;
    }
    switch (power.source) {
        case RC:
            power.overhead_us = power.startup_us + 3500;
            p33_write(P3_PMU_CON1, 0x44);
            p33_write(P3_LP_TMR0_CLK, 0x44);
            if (startup)
                rc_start();
            break;
        case LOW_SPEED_XTAL:
            power.overhead_us = 1500;
            p33_write(P3_PMU_CON1, 0x43);
            p33_write(P3_LP_TMR0_CLK, 0x43);
            break;
        case SYSTEM_XTAL:
            power.overhead_us = 1500;
            p33_write(P3_PMU_CON1, 0x71);
            p33_write(P3_LP_TMR0_CLK, 0x71);
            break;
    }
    if (startup) {
        if (power.source != LOW_SPEED_XTAL)
            p33_write(P3_OSL_CON, 0);
        p33_write(R3_PR_DIE, 0);
    }
    p33_write(P3_PMU_CON2, 3);
    power.overhead = sleep_timer_cycles(power.overhead_us);
    if (startup) {
        power.preparation = sleep_timer_cycles(1);
        p33_write(P3_LP_PRP0, power.preparation >> 8);
        p33_write(P3_LP_PRP1, power.preparation);
    }
    /* Round up each interval independently, including both margins. */
    power.minimum = power.preparation + power.overhead + sleep_timer_cycles(1150);
    power.minimum += sleep_timer_cycles(1500);
    power.minimum += sleep_timer_cycles(1500);
}

void power_start(void)
{
    power.flags = 0;
    power.sleep_clock = SYSTEM_XTAL;
    power.startup_us = 0;
    power.weak_level = 4;
    power.source = SYSTEM_XTAL;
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

void power_cancel_sleep(void)
{
    power.suspended = 0;
}
