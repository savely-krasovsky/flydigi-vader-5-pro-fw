#include "driver/power.h"
#include "driver/p33.h"
#include "driver/br23.h"
#include "driver/regulator.h"
#include "driver/sleep_clock.h"
#include "driver/sleep_timer.h"
#include "driver/standby.h"
#include "driver/wakeup.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/tick.h"

PowerState power;

void power_reset(void)
{
    p33_reset();
}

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
        if (!client->ops || !client->ops->timeout)
            continue;
        uint32_t usec = client->ops->timeout(client->context);
        if (!usec)
            return 0;
        if (usec < limit)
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

static void select_sleep_clock(void)
{
    enum { RC = 0, LOW_SPEED_XTAL = 1, SYSTEM_XTAL = 2 };
    uint32_t hz = 0;
    if (power.source == RC)
        hz = controller.rc_frequency;
    else if (power.source == SYSTEM_XTAL)
        hz = power.oscillator_hz;
    power.active_source = power.source;
    sleep_clock_set(hz);
    if (power.source == SYSTEM_XTAL)
        power.frequency >>= 6;

    p33_write(P3_PMU_CON0, 9);
    switch (power.source) {
        case RC:
            power.overhead_us = power.startup_us + 3500;
            p33_write(P3_PMU_CON1, 0x44);
            p33_write(P3_LP_TMR0_CLK, 0x44);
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
    p33_write(P3_PMU_CON2, 3);
    power.overhead = sleep_timer_cycles(power.overhead_us);
    /* Round up each interval independently, including both margins. */
    power.minimum = power.preparation + power.overhead + sleep_timer_cycles(1150);
    power.minimum += sleep_timer_cycles(1500);
    power.minimum += sleep_timer_cycles(1500);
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
            select_sleep_clock();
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
