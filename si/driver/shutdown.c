#include "driver/shutdown.h"
#include "driver/charger.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "driver/regulator.h"
#include "driver/rtc_gpio.h"
#include "driver/wakeup.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/task.h"

void shutdown_signal(void)
{
    controller.stopping = 1;
    task_delay(1);
    rtc_pullup(0, false);
    rtc_pulldown_disable(0);
    rtc_digital(0, true);
    rtc_trigger_low();
}

/* The next stage runs with interrupts masked until the supply drops. */
uint8_t shutdown_prepare(void)
{
    critical_enter();
    regulator_select(POWER_LDO15);
    if (power.power_off)
        power.power_off();
    wake_pins_configure(active_wake);
    p33_and(P3_WDT_CON, 0xef);
    p33_and(P3_VLD_KEEP, 0xfb);
    p33_and(P3_ANA_CON2, 0xf7);
    charger_update(P3_CHG_CON0, 0, 1, 0);
    charger_update(P3_CHG_CON0, 1, 1, 0);
    p33_and(P3_VLVD_CON, 0xfe);
    p33_update(P3_LVCMP_CON, 4, 1, 1);
    p33_write(P3_ANA_KEEP, 0);
    p33_write(P3_LP_TMR0_CON, 0);
    p33_write(P3_LP_TMR1_CON, 0);
    p33_write(P3_LP_PRP0, 0);
    p33_write(P3_LP_PRP1, 0);
    p33_write(P3_LP_STB0_STB1, 0);
    p33_write(P3_LP_STB2_STB3, 0);
    p33_write(P3_LP_STB4_STB5, 0);
    p33_write(P3_LP_STB6, 0);
    p33_or(P3_IVS_SET, 0x20);
    p33_and(P3_PMU_CON0, 0xfe);
    p33_or(P3_PMU_CON0, 1);
    p33_or(P3_PMU_CON0, 2);
    p33_or(P3_ANA_CON0, 0x80);
    p33_write(P3_PMU_CON1, 0);
    p33_write(P3_LP_TMR0_CLK, 0);
    p33_write(P3_PMU_CON4, 1);
    p33_update(P3_OSL_CON, 0, 8, 0);
    p33_update(P3_ANA_CON4, 1, 3, 0);
    p33_and(P3_ANA_CON4, 0xfe);
    p33_write(P3_LRC_CON0, 0);
    p33_write(P3_LRC_CON1, 0);
    p33_and(P3_ANA_CON1, 0xf7);
    return wake_sources();
}
