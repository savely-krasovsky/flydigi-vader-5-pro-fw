#include "driver/regulator.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/power_state.h"

void power_reset(void)
{
    p33_reset();
}

void regulator_select(RegulatorMode mode)
{
    if (power.mode == mode)
        return;
    power.mode = mode;
    if (mode == POWER_DCDC15) {
        power_reset();
        p33_or(P3_ANA_CON0, 8);
        p33_or(P3_ANA_CON1, 4);
        p33_and(P3_ANA_CON1, 0xfd);
        p33_update(P3_ANA_CON7, 0, 2, 2);
        p33_update(P3_ANA_CON7, 2, 2, 1);
        p33_update(P3_ANA_CON7, 4, 2, 2);
        standby_delay(1000);
        PMU_CONTROL |= KEEP_CLOCKS;
        p33_and(P3_ANA_CON0, ~LDO13_ENABLE);
    } else if (mode == POWER_LDO15) {
        p33_or(P3_ANA_CON0, LDO13_ENABLE);
        p33_and(P3_ANA_CON0, 0xf7);
        standby_delay(1);
    }
}
