#ifndef SI_SLEEP_SOURCE_H
#define SI_SLEEP_SOURCE_H

#include "driver/p33.h"
#include "driver/power.h"
#include "driver/sfc.h"
#include "driver/sleep_clock.h"
#include "driver/sleep_timer.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"

enum { RC = 0, LOW_SPEED_XTAL = 1, SYSTEM_XTAL = 2 };

static void rc_start(void)
{
    p33_write(P3_LRC_CON0, 0x41);
    p33_write(P3_LRC_CON1, 0x3e);
    controller.rc_enabled = 1;
    controller.rc_source = true;
    controller.rc_average = 1;
    if (!(RC_CONTROL & 1))
        rc_timer_enable(true);
    interrupt_register(IRQ_RC_TIMER, 2, rc_timer_irq);
    controller.rc_ready = rc_calibrate;
}

static inline void select_internal_rc(void)
{
    power.overhead_us = power.startup_us + 3500;
    p33_write(P3_PMU_CON1, 0x44);
    p33_write(P3_LP_TMR0_CLK, 0x44);
}

static inline void select_system_xtal(void)
{
    power.overhead_us = 1500;
    p33_write(P3_PMU_CON1, 0x71);
    p33_write(P3_LP_TMR0_CLK, 0x71);
}

static inline void select_low_speed_xtal(void)
{
    power.overhead_us = 1500;
    p33_write(P3_PMU_CON1, 0x43);
    p33_write(P3_LP_TMR0_CLK, 0x43);
}

static inline void select_sleep_clock(bool startup)
{
    uint32_t hz;
    if (startup)
        hz = power.oscillator_hz;
    else {
        uint8_t source = power.source;
        if (source == SYSTEM_XTAL) {
            hz = power.oscillator_hz;
            power.active_source = SYSTEM_XTAL;
        } else if (source == RC) {
            hz = controller.rc_frequency;
            power.active_source = RC;
        } else {
            hz = 0;
            power.active_source = source;
        }
    }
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
    /* Live RC selection reuses the running calibration timer. Only
     * boot installs its interrupt and initializes the sample history. */
    if (!startup && power.source == RC) {
        select_internal_rc();
    } else if (power.source == SYSTEM_XTAL) {
        select_system_xtal();
    } else if (power.source == LOW_SPEED_XTAL) {
        select_low_speed_xtal();
    } else if (power.source == RC) {
        select_internal_rc();
        rc_start();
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

#endif
