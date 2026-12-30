#include "driver/regulator.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"

enum { DCDC_START_US = 1000 };

void regulator_select(RegulatorMode mode)
{
    if (power.mode == mode)
        return;
    power.mode = mode;
    if (mode == POWER_DCDC15) {
        power_reset();
        p33_or_1byte(P3_ANA_CON0, DCDC13_ENABLE);
        p33_or_1byte(P3_ANA_CON1, DCDC_PFM_MODE);
        p33_and_1byte(P3_ANA_CON1, (uint8_t)~DCDC_RAMP_ENABLE);
        P33_CON_SET(P3_ANA_CON7, P33_FIELD(DCDC_BIAS), DCDC_BIAS_2_UA);
        P33_CON_SET(P3_ANA_CON7, P33_FIELD(DCDC_DUTY), 1);
        P33_CON_SET(P3_ANA_CON7, P33_FIELD(DCDC_OSCILLATOR), DCDC_1030_KHZ);
        standby_delay(DCDC_START_US);
        JL_P33->PMU_CON |= KEEP_CLOCKS;
        p33_and_1byte(P3_ANA_CON0, (uint8_t)~LDO13_ENABLE);
    } else if (mode == POWER_LDO15) {
        p33_or_1byte(P3_ANA_CON0, LDO13_ENABLE);
        p33_and_1byte(P3_ANA_CON0, (uint8_t)~DCDC13_ENABLE);
        standby_delay(1);
    }
}
