#include "driver/power.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/regulator_sleep.h"
#include "driver/shutdown.h"
#include "cpu/br23/sleep_clock.h"
#include "cpu/br23/sleep_source.h"
#include "cpu/br23/sleep_timer.h"
#include "cpu/br23/standby.h"
#include "driver/wake_timer.h"
#include "driver/wakeup.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"
#include "driver/cpu/br23/asm/power_interface.h"

_Static_assert(sizeof(PowerOps) == 36 && offsetof(PowerOps, get_timeout) == 4 &&
                   offsetof(PowerOps, suspend_probe) == 8 &&
                   offsetof(PowerOps, suspend_post) == 12 && offsetof(PowerOps, resume) == 16 &&
                   offsetof(PowerOps, resume_post) == 20,
               "power operations");

PowerState power;

void power_reset(void)
{
    p33_reset();
}

void watchdog_command(uint8_t mask)
{
    p33_or_1byte(P3_WDT_CON, mask);
}

void watchdog_feed(void)
{
    watchdog_command(WATCHDOG_CLEAR);
}

void watchdog_set(uint8_t value)
{
    p33_tx_1byte(P3_WDT_CON, value);
}

uint32_t power_timeout(ListHead *head)
{
    uint32_t limit = UINT32_MAX;
    for (ListHead *link = head->next; link != head; link = link->next) {
        PowerClient *client = (PowerClient *)link;
        uint32_t usec = UINT32_MAX;
        if (client->ops && client->ops->get_timeout) {
            usec = client->ops->get_timeout(client->context);
            if (!usec)
                return 0;
        }
        if (limit > usec)
            limit = usec;
    }
    return limit == UINT32_MAX ? 0 : limit;
}

/* The clients of the radio allow a sleep of the system when their timer runs
 * and leaves time for it, or when there is no client. */
static bool clients_allow_sleep(void)
{
    if (!sleep_timer_active(0))
        return power.clients.next == &power.clients;
    uint32_t remaining = sleep_timer_remaining();
    /* The client timer may expire during the two counter reads. */
    return sleep_timer_active(0) && remaining > power.minimum;
}

static void enter_standby(uint32_t duration)
{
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
}

static void system_sleep(void)
{
    uint32_t timeout = power_timeout(&power.system);
    if (!timeout || !clients_allow_sleep())
        return;

    bool programmed = sleep_timer_set(P3_LP_RSC10, timeout);
    p33_or_1byte(P3_LP_TMR1_CON, LP_TIMER_ENABLE);
    if (timeout != POWER_FOREVER) {
        p33_tx_1byte(P3_PMU_CON4, TIMER_SYSTEM);
        PMU_CONTROL |= PMU_POWER_DOWN;
    }
    if (!programmed)
        return;

    uint32_t duration = sleep_timer_period(P3_LP_PRD10);
    power.duration = duration;
    power_suspend(&power.system, duration);
    uint8_t level = p33_rx_1byte(P3_ANA_CON9) & SYSVDD_LEVEL;
    if (level < SYSVDD_1200_MV)
        P33_CON_SET(P3_ANA_CON9, P33_FIELD(SYSVDD_LEVEL), SYSVDD_1200_MV);
    enter_standby(duration);

    uint8_t wake = wake_sources();
    if (sleep_timer_active(1)) {
        /* On early wake the board saw the planned duration, but the
         * scheduler only advances by the elapsed time. */
        power.duration = sleep_timer_elapsed(TIMER_SYSTEM);
        power_resume(power.duration);
        p33_and_1byte(P3_LP_TMR1_CON, (uint8_t)~LP_TIMER_ENABLE);
        p33_or_1byte(P3_LP_TMR1_CON, LP_TIMER_ACK_PERIOD);
        p33_or_1byte(P3_LP_TMR1_CON, LP_TIMER_ACK_WAKE);
    } else {
        power_resume(duration);
    }
    if (wake & WAKE_BLUETOOTH)
        sleep_timer_rearm();
    P33_CON_SET(P3_ANA_CON9, P33_FIELD(SYSVDD_LEVEL), level);
}

void power_sleep(void)
{
    critical_enter();
    if (!tick_is_paused()) {
        power.duration = 0;
        if ((power.flags & SYSTEM_SLEEP) && power.system.next != &power.system) {
            critical_enter();
            system_sleep();
            local_irq_enable();
        }
    }
    local_irq_enable();
}

void power_request_sleep(void)
{
    if (power.defer_sleep) {
        power.suspended = 1;
        return;
    }
    if (!(power.flags & SYSTEM_SLEEP) || power.clients.next == &power.clients)
        return;

    critical_enter();
    uint32_t timeout = power_timeout(&power.clients);
    if (power.source == RC_OSCILLATOR)
        rc_calibrate();
    if (timeout > power.overhead_us + 1) {
        if (power.active_source != power.source)
            select_sleep_clock(NULL);
        /* A running counter must not be programmed again. */
        if (sleep_timer_active(0))
            for (;;) {
            }
        bool programmed = sleep_timer_set(P3_LP_RSC00, timeout);
        p33_tx_1byte(P3_PMU_CON4, TIMER_CLIENTS_START);
        if (programmed) {
            power.client_duration = sleep_timer_period(P3_LP_PRD00);
            power_suspend(&power.clients, power.client_duration);
        }
    }
    local_irq_enable();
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
    return list_link_tail(&client->link, head);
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

void power_set_wvdd(uint8_t level)
{
    power.weak_level = level;
}

void power_start(const PowerConfig *config)
{
    power.flags = config->flags;
    power.sleep_clock = config->source;
    power.startup_us = config->startup_us;
    power_set_wvdd(config->weak_level);
    power.source = config->source;
    power.active_source = config->source;
    power.oscillator_hz = config->oscillator_hz;
    select_sleep_clock(config);

    p33_tx_1byte(P3_WLDO12_AUTO, 0xa0);
    p33_and_1byte(P3_VLD_KEEP, (uint8_t)~KEEP_FLASH);
    P33_CON_SET(P3_ANA_CON5, P33_FIELD(VDDIOM_LEVEL), config->vddiom);
    P33_CON_SET(P3_ANA_CON5, P33_FIELD(VDDIOW_LEVEL), config->vddiow);
    p33_rx_1byte(P3_ANA_CON5);
    p33_rx_1byte(P3_ANA_CON5);
    p33_or_1byte(P3_ANA_CON0, RC_250K_ENABLE);
    P33_CON_SET(P3_ANA_KEEP, 0, 6, 0);
    p33_or_1byte(P3_ANA_CON2, VDDOK_DISABLE);
    p33_and_1byte(P3_VLD_KEEP, (uint8_t)~KEEP_SYSVDD);
    p33_and_1byte(P3_ANA_CON1, (uint8_t)~WLDO06_ENABLE);
    standby_override(false);
    sleep_timer_start();
}

/* Wake acknowledgements remain callable while flash is suspended. */
#pragma code_seg(".ram_code.power")

void p33_reset(void)
{
    P33_CON_SET(P3_PR_PWR, P33_FIELD(PMU_RESET), 1);
}

void power_cancel_sleep(void)
{
    power.suspended = 0;
}
