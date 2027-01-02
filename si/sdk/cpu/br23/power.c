#include "driver/power.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/regulator_sleep.h"
#include "cpu/br23/sleep_clock.h"
#include "cpu/br23/sleep_source.h"
#include "cpu/br23/sleep_timer.h"
#include "cpu/br23/standby.h"
#include "cpu/br23/wake_source.h"
#include "driver/wake_timer.h"
#include "driver/wakeup.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"

_Static_assert(sizeof(PowerOps) == 36 && offsetof(PowerOps, get_timeout) == 4 &&
                   offsetof(PowerOps, suspend_probe) == 8 &&
                   offsetof(PowerOps, suspend_post) == 12 && offsetof(PowerOps, resume) == 16 &&
                   offsetof(PowerOps, resume_post) == 20,
               "power operations");

void power_reset(void)
{
    p33_soft_reset();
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
    if (!__hw_nv_timer_is_runnig(0))
        return low_power_hdl.clients.next == &low_power_hdl.clients;
    uint32_t remaining = sleep_timer_remaining();
    /* The client timer may expire during the two counter reads. */
    return __hw_nv_timer_is_runnig(0) && remaining > low_power_hdl.minimum;
}

static void enter_standby(uint32_t duration)
{
    rc_timer_enable(false);
    if (low_power_hdl.enter)
        low_power_hdl.enter(1);
    power_io_save();
    if (low_power_hdl.enter)
        low_power_hdl.enter(2);

    regulator_suspend();
    standby_enter();
    regulator_resume();
    power_io_restore();
    if (low_power_hdl.exit)
        low_power_hdl.exit(duration);
    rc_timer_enable(true);
    if (low_power_hdl.reset_on_wake)
        power_reset();
}

static void system_sleep(void)
{
    uint32_t timeout = power_timeout(&low_power_hdl.system);
    if (!timeout || !clients_allow_sleep())
        return;

    bool programmed = sleep_timer_set(P3_LP_RSC10, timeout);
    __hw_nv_timer1_enable();
    if (timeout != POWER_FOREVER) {
        p33_tx_1byte(P3_PMU_CON4, TIMER_SYSTEM);
        JL_P33->PMU_CON |= PMU_POWER_DOWN;
    }
    if (!programmed)
        return;

    uint32_t duration = __hw_nv_timer_get_period(P3_LP_PRD10);
    low_power_hdl.duration = duration;
    power_suspend(&low_power_hdl.system, duration);
    uint8_t level = GET_SYSVDD_VOL_SEL();
    if (level < SYSVDD_VOL_SEL_120V)
        SYSVDD_VOL_SEL(SYSVDD_VOL_SEL_120V);
    enter_standby(duration);

    uint8_t wake = power_wakeup_exit();
    if (__hw_nv_timer_is_runnig(1)) {
        /* On early wake the board saw the planned duration, but the
         * scheduler only advances by the elapsed time. */
        low_power_hdl.duration = __hw_nv_timer_get_pass_time(TIMER_SYSTEM);
        __low_power_sys_resume(low_power_hdl.duration);
        __hw_nv_timer1_disable();
    } else {
        __low_power_sys_resume(duration);
    }
    if (wake & BLUETOOTH_RESUME)
        sleep_timer_rearm();
    SYSVDD_VOL_SEL(level);
}

void power_sleep(void)
{
    critical_enter();
    if (!tick_is_paused()) {
        low_power_hdl.duration = 0;
        if ((low_power_hdl.flags & SLEEP_EN) &&
            low_power_hdl.system.next != &low_power_hdl.system) {
            critical_enter();
            system_sleep();
            local_irq_enable();
        }
    }
    local_irq_enable();
}

void power_request_sleep(void)
{
    if (low_power_hdl.defer_sleep) {
        low_power_hdl.suspended = 1;
        return;
    }
    if (!(low_power_hdl.flags & SLEEP_EN) || low_power_hdl.clients.next == &low_power_hdl.clients)
        return;

    critical_enter();
    uint32_t timeout = power_timeout(&low_power_hdl.clients);
    if (low_power_hdl.source == OSC_TYPE_LRC)
        rc_calibrate();
    if (timeout > low_power_hdl.overhead_us + 1) {
        if (low_power_hdl.active_source != low_power_hdl.source)
            select_sleep_clock(NULL);
        /* A running counter must not be programmed again. */
        if (__hw_nv_timer_is_runnig(0))
            for (;;) {
            }
        bool programmed = sleep_timer_set(P3_LP_RSC00, timeout);
        p33_tx_1byte(P3_PMU_CON4, TIMER_CLIENTS_START);
        if (programmed) {
            low_power_hdl.client_duration = __hw_nv_timer_get_period(P3_LP_PRD00);
            power_suspend(&low_power_hdl.clients, low_power_hdl.client_duration);
        }
    }
    local_irq_enable();
}

void power_set_board(void (*enter)(unsigned stage), void (*exit)(uint32_t usec),
                     void (*power_off)(void))
{
    low_power_hdl.enter = enter;
    low_power_hdl.exit = exit;
    low_power_hdl.power_off = power_off;
    low_power_hdl.off_mode = 0;
}

void power_start(const PowerConfig *config)
{
    low_power_hdl.flags = config->flags;
    low_power_hdl.sleep_clock = config->source;
    low_power_hdl.startup_us = config->startup_us;
    power_set_wvdd(config->weak_level);
    low_power_hdl.source = config->source;
    low_power_hdl.active_source = config->source;
    low_power_hdl.oscillator_hz = config->oscillator_hz;
    select_sleep_clock(config);

    p33_tx_1byte(P3_WLDO12_AUTO, 0xa0);
    FLASH_KEEP(0);
    VDDIOM_VOL_SEL(config->vddiom);
    VDDIOW_VOL_SEL(config->vddiow);
    p33_rx_1byte(P3_ANA_CON5);
    p33_rx_1byte(P3_ANA_CON5);
    RC_250k_EN(1);
    P33_CON_SET(P3_ANA_KEEP, 0, 6, 0);
    VDDOK_DIS(1);
    SYS_VDD_KEEP(0);
    WLDO06_EN(0);
    standby_override(false);
    sleep_timer_start();
}
