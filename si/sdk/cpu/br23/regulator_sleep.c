#include "cpu/br23/regulator_sleep.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/sleep_source.h"
#include "cpu/br23/standby.h"
#include "cpu/br23/standby_state.h"

/* charge.c keeps a shadow of CHG_CON0 while the P33 bus is asleep. */
extern volatile uint8_t chg_con0;
enum { CHARGE_ENABLE = BIT(0) };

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
    if (sleeping ? low_power_hdl.source == OSC_TYPE_BT_OSC : !low_power_hdl.shunt)
        D2SH_EN_SW(1);
    else
        D2SH_EN_SW(0);
}

void regulator_suspend(void)
{
    standby_voltage(low_power_hdl.weak_level);
    VCM_DET_EN(0);
    PMU_DET_EN(0);
    if (pled_enabled()) {
        standby_voltage(PLED_LEVEL);
        PWM_LED_KEEP(1);
    }
    P33_VLVD_EN(0);
    set_shunt(true);

    bool keep_oscillator = low_power_hdl.source == OSC_TYPE_BT_OSC;
    uint32_t setting = WIRELESS_ANALOG[9] & ~0x7fffu;
    if (keep_oscillator) {
        WIRELESS_ANALOG[9] = setting | 0x102;
        WIRELESS_ANALOG[8] = 0x3211990d;
    } else {
        WIRELESS_ANALOG[9] = setting | 0x706;
        WIRELESS_ANALOG[8] = 0x33199ccb;
    }
    if (low_power_hdl.mode == PWR_DCDC15)
        LDO13_EN(1);
    standby_state.vd13_level = GET_VD13_HD_SEL();

    if (low_power_hdl.source == OSC_TYPE_BT_OSC) {
        JL_P33->PMU_CON &= ~(1u << 12);
        JL_P33->PMU_CON |= KEEP_CLOCKS;
        p33_or_1byte(P3_ANA_KEEP, KEEP_OSCILLATOR);
        SYSVDD_BYPASS_EN(0);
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
    if (low_power_hdl.mode == PWR_DCDC15)
        LDO13_EN(0);
    if (low_power_hdl.source != OSC_TYPE_BT_OSC) {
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
    WLDO06_EN(0);
    standby_override(false);
    VCM_DET_EN(1);
    PMU_DET_EN(1);
    P33_VLVD_EN(1);
    set_shunt(false);
    if (pled_enabled())
        PWM_LED_KEEP(0);
}
