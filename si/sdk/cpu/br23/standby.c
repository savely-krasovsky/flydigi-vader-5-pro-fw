#include "cpu/br23/standby.h"
#include "driver/br23.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/sfc.h"
#include "cpu/br23/standby_state.h"

StandbyState standby_state;

/* Include the local helpers that run before flash fetches resume. */
#pragma code_seg(".ram_code.standby")

void standby_voltage(uint8_t level)
{
    enum { AUTO_SETTING = 0x17, AUTO_LEVEL_SHIFT = 5 };
    p33_tx_1byte(P3_WLDO06_AUTO, AUTO_SETTING | (level << AUTO_LEVEL_SHIFT));
}

void standby_override(bool enable)
{
    enum { WLDO06_OVERRIDE = 1u << 4 };
    if (enable)
        p33_or_1byte(P3_IVS_SET, WLDO06_OVERRIDE);
    else
        p33_or_1byte(P3_IVS_CLR, WLDO06_OVERRIDE);
}

static void sfc_wake(void)
{
    JL_P33->PMU_CON &= ~PMU_HOLD_FLASH_PINS;
    if (!flash_route()) {
        const FlashPins *pins = &standby_state.flash_pins;
        JL_PORTD->DIR = pins->direction;
        JL_PORTD->HD = pins->drive;
        JL_PORTD->HD0 = pins->high_drive;
        JL_PORTD->PU = pins->pullup;
        JL_PORTD->PD = pins->pulldown;
        JL_PORTD->DIE = pins->digital;
        JL_PORTD->DIEH = pins->digital_high;
    }
    JL_SFC->CON |= SFC_ENABLE;
}

void standby_enter(void)
{
    enum { VDC13_SETTLE_US = 10 };
    sfc_sleep();
    p33_tx_1byte(P3_PMU_CON4, 1);
    if (JL_P33->PMU_CON & (1u << 6))
        power.reset_on_wake = 1;
    if (JL_P33->PMU_CON & (1u << 7))
        power.reset_on_wake = 1;

    standby_override(true);
    p33_or_1byte(P3_ANA_CON1, WLDO06_ENABLE);
    JL_P33->PMU_CON |= PMU_POWER_DOWN;
    while (p33_rx_1byte(P3_PMU_CON5) & 1) {
    }
    /* Allow three instruction cycles for the PMU before restoring VD13. */
    __builtin_pi32v2_nop();
    __builtin_pi32v2_nop();
    __builtin_pi32v2_nop();
    P33_CON_SET(P3_ANA_CON6, P33_FIELD(VDC13_LEVEL), standby_state.vd13_level);
    standby_delay(VDC13_SETTLE_US);
    sfc_wake();
}
