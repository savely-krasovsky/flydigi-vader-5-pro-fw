#include "cpu/br23/regulator_sleep.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "driver/regulator.h"
#include "cpu/br23/sleep_source.h"
#include "cpu/br23/standby.h"
#include "cpu/br23/standby_state.h"

/* charge.c keeps a shadow of CHG_CON0 while the P33 bus is asleep. */
extern volatile uint8_t chg_con0;

MODULE_STATE uint32_t saved_divider;

/* The least level of the weak regulator that still feeds the LED driver. */
enum { PLED_LEVEL = 6 };

/* P3_ANA_KEEP */
enum { KEEP_CHARGER = 1u << 5, KEEP_OSCILLATOR = 1u << 2 | KEEP_CHARGER };

static bool pled_enabled(void)
{
    return JL_PLED->CON0 & 1;
}

static void set_shunt(bool sleeping)
{
    if (sleeping ? power.source == SYSTEM_XTAL : !power.shunt)
        p33_or_1byte(P3_ANA_CON2, D2SH_ENABLE);
    else
        p33_and_1byte(P3_ANA_CON2, (uint8_t)~D2SH_ENABLE);
}

void regulator_suspend(void)
{
    standby_voltage(power.weak_level);
    p33_and_1byte(P3_ANA_CON2, (uint8_t)~VCM_DETECT);
    p33_and_1byte(P3_ANA_CON4, (uint8_t)~PMU_DETECT_ENABLE);
    if (pled_enabled()) {
        standby_voltage(PLED_LEVEL);
        p33_or_1byte(P3_VLD_KEEP, KEEP_PWM_LED);
    }
    p33_and_1byte(P3_VLVD_CON, (uint8_t)~LOW_VOLTAGE_DETECT);
    set_shunt(true);

    bool keep_oscillator = power.source == SYSTEM_XTAL;
    uint32_t setting = WIRELESS_ANALOG[9] & ~0x7fffu;
    if (keep_oscillator) {
        WIRELESS_ANALOG[9] = setting | 0x102;
        WIRELESS_ANALOG[8] = 0x3211990d;
    } else {
        WIRELESS_ANALOG[9] = setting | 0x706;
        WIRELESS_ANALOG[8] = 0x33199ccb;
    }
    if (power.mode == POWER_DCDC15)
        p33_or_1byte(P3_ANA_CON0, LDO13_ENABLE);
    standby_state.vd13_level = p33_rx_1byte(P3_ANA_CON6) & VDC13_LEVEL;

    if (power.source == SYSTEM_XTAL) {
        JL_P33->PMU_CON &= ~(1u << 12);
        JL_P33->PMU_CON |= KEEP_CLOCKS;
        p33_or_1byte(P3_ANA_KEEP, KEEP_OSCILLATOR);
        p33_and_1byte(P3_ANA_CON1, (uint8_t)~SYSVDD_BYPASS);
    } else {
        JL_P33->PMU_CON &= ~KEEP_CLOCKS;
        p33_and_1byte(P3_ANA_KEEP, (uint8_t)~KEEP_OSCILLATOR);
        if (chg_con0 & CHARGE_ENABLE)
            p33_or_1byte(P3_ANA_KEEP, KEEP_CHARGER);
        else
            pled_enabled();
        JL_CLOCK->CLK_CON0 |= CLOCK_RC_ENABLE | CLOCK_RC_FAST;
        JL_CLOCK->CLK_CON0 &= ~CLOCK_MAIN_OSCILLATOR;
        saved_divider = JL_CLOCK->SYS_DIV;
        JL_CLOCK->SYS_DIV = 0;
    }
}

void regulator_resume(void)
{
    JL_P33->PMU_CON |= KEEP_CLOCKS;
    if (power.mode == POWER_DCDC15)
        p33_and_1byte(P3_ANA_CON0, (uint8_t)~LDO13_ENABLE);
    if (power.source != SYSTEM_XTAL) {
        /* The core runs from the RC oscillator until the crystal is stable. */
        enum { CRYSTAL_START_CYCLES = 16000 };
        JL_TIMER0->CON = TIMER_CLEAR;
        JL_TIMER0->CNT = 0;
        JL_TIMER0->PRD = CRYSTAL_START_CYCLES;
        JL_TIMER0->CON = TIMER_COUNT;
        while (!(JL_TIMER0->CON & TIMER_ELAPSED)) {
        }
        JL_TIMER0->CON = TIMER_CLEAR;
        JL_CLOCK->SYS_DIV = saved_divider;
        JL_CLOCK->CLK_CON0 |= CLOCK_MAIN_OSCILLATOR;
    }
    p33_and_1byte(P3_ANA_CON1, (uint8_t)~WLDO06_ENABLE);
    standby_override(false);
    p33_or_1byte(P3_ANA_CON2, VCM_DETECT);
    p33_or_1byte(P3_ANA_CON4, PMU_DETECT_ENABLE);
    p33_or_1byte(P3_VLVD_CON, LOW_VOLTAGE_DETECT);
    set_shunt(false);
    if (pled_enabled())
        p33_and_1byte(P3_VLD_KEEP, (uint8_t)~KEEP_PWM_LED);
}
