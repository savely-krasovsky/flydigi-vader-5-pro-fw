#include "driver/regulator.h"
#include "driver/br23.h"
#include "driver/charger.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "driver/standby.h"
#include "reconstruction/ram.h"

enum {
    BT_OSCILLATOR = 2,
    PLED_LEVEL = 6,
    VCM_DETECT = 1u << 3,
    SHUNT = 1u << 4,
    LDO13_ENABLE = 1u << 2,
    WLDO06_ENABLE = 1u << 3,
    KEEP_ANALOG = 0x24,
    KEEP_CLOCKS = 0x8400,
    CLOCK_ENABLE = 1u << 8
};

void regulator_select(RegulatorMode mode)
{
    if (power.mode == mode)
        return;
    power.mode = mode;
    if (mode == POWER_LDO15) {
        p33_or(P3_ANA_CON0, LDO13_ENABLE);
        p33_and(P3_ANA_CON0, 0xf7);
        standby_delay(1);
    } else if (mode == POWER_DCDC15) {
        p33_reset();
        p33_or(P3_ANA_CON0, 8);
        p33_or(P3_ANA_CON1, 4);
        p33_and(P3_ANA_CON1, 0xfd);
        p33_update(P3_ANA_CON7, 0, 2, 2);
        p33_update(P3_ANA_CON7, 2, 2, 1);
        p33_update(P3_ANA_CON7, 4, 2, 2);
        standby_delay(1000);
        PMU_CONTROL |= KEEP_CLOCKS;
        p33_and(P3_ANA_CON0, ~LDO13_ENABLE);
    }
}

static bool pled_enabled(void)
{
    return PLED_CONTROL & 1;
}

static void set_shunt(bool sleeping)
{
    if (sleeping ? power.source == BT_OSCILLATOR : !power.shunt)
        p33_or(P3_ANA_CON2, SHUNT);
    else
        p33_and(P3_ANA_CON2, ~SHUNT);
}

void regulator_suspend(void)
{
    standby_voltage(power.weak_level);
    p33_and(P3_ANA_CON2, ~VCM_DETECT);
    p33_and(P3_ANA_CON4, 0xfe);
    if (pled_enabled()) {
        standby_voltage(PLED_LEVEL);
        p33_or(P3_VLD_KEEP, 8);
    }
    p33_and(P3_VLVD_CON, 0xfe);
    set_shunt(true);

    bool keep_oscillator = power.source == BT_OSCILLATOR;
    uint32_t setting = WIRELESS_ANALOG[9] & ~0x7fffu;
    WIRELESS_ANALOG[9] = setting | (keep_oscillator ? 0x102 : 0x706);
    WIRELESS_ANALOG[8] = keep_oscillator ? 0x3211990d : 0x33199ccb;
    if (power.mode == POWER_DCDC15)
        p33_or(P3_ANA_CON0, LDO13_ENABLE);
    controller.vd13_level = p33_read(P3_ANA_CON6) & 7;

    if (power.source == BT_OSCILLATOR) {
        PMU_CONTROL &= ~(1u << 12);
        PMU_CONTROL |= KEEP_CLOCKS;
        p33_or(P3_ANA_KEEP, KEEP_ANALOG);
        p33_and(P3_ANA_CON1, 0x7f);
    } else {
        PMU_CONTROL &= ~KEEP_CLOCKS;
        p33_and(P3_ANA_KEEP, ~KEEP_ANALOG);
        if (charger_control & 1)
            p33_or(P3_ANA_KEEP, 1u << 5);
        else
            pled_enabled();
        CLOCK_CONTROL0 |= 3;
        CLOCK_CONTROL0 &= ~CLOCK_ENABLE;
        controller.saved_divider = SYSTEM_DIVIDER;
        SYSTEM_DIVIDER = 0;
    }
}

void regulator_resume(void)
{
    PMU_CONTROL |= KEEP_CLOCKS;
    if (power.mode == POWER_DCDC15)
        p33_and(P3_ANA_CON0, ~LDO13_ENABLE);
    if (power.source != BT_OSCILLATOR) {
        enum { CLEAR = 1u << 14, PENDING = 1u << 15 };
        TIMER0->control = CLEAR;
        TIMER0->count = 0;
        TIMER0->period = 16000;
        TIMER0->control = 1;
        while (!(TIMER0->control & PENDING)) {
        }
        TIMER0->control = CLEAR;
        SYSTEM_DIVIDER = controller.saved_divider;
        CLOCK_CONTROL0 |= CLOCK_ENABLE;
    }
    p33_and(P3_ANA_CON1, ~WLDO06_ENABLE);
    standby_override(false);
    p33_or(P3_ANA_CON2, VCM_DETECT);
    p33_or(P3_ANA_CON4, 1);
    p33_or(P3_VLVD_CON, 1);
    set_shunt(false);
    if (pled_enabled())
        p33_and(P3_VLD_KEEP, 0xf7);
}
