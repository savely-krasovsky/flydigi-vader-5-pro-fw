#include "driver/regulator.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"

enum { DCDC_START_US = 1000 };

/* Earphone and AC63 omit DCDC13_EN. */
enum { DCDC13_ENABLE = BIT(3) };

void regulator_select(RegulatorMode mode)
{
    if (power.mode == mode)
        return;
    power.mode = mode;
    if (mode == POWER_DCDC15) {
        power_reset();
        p33_or_1byte(P3_ANA_CON0, DCDC13_ENABLE);
        BTDCDC_PFM_MODE(1);
        BTDCDC_RAMP_EN(0);
        BTDCDC_BIAS_HD_SEL(BTDCDC_BIAS_HD_SEL_2uA);
        BTDCDC_DUTY_SEL(1);
        BTDCDC_OSC_SEL(BTDCDC_OSC_SEL1030MHz);
        standby_delay(DCDC_START_US);
        JL_P33->PMU_CON |= KEEP_CLOCKS;
        LDO13_EN(0);
    } else if (mode == POWER_LDO15) {
        LDO13_EN(1);
        p33_and_1byte(P3_ANA_CON0, (uint8_t)~DCDC13_ENABLE);
        standby_delay(1);
    }
}
