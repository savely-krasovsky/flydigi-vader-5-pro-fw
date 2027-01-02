#include "cpu/br23/sleep_source.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/rc_state.h"
#include "cpu/br23/sfc.h"
#include "cpu/br23/sleep_clock.h"
#include "driver/wake_timer.h"
#include "kernel/interrupt.h"

/* Codes of P3_PMU_CON1 and P3_LP_TMR0_CLK for each clock of the PMU. */
enum { CLOCK_CODE_RC = 0x44, CLOCK_CODE_SYSTEM_XTAL = 0x71, CLOCK_CODE_LOW_SPEED_XTAL = 0x43 };

/* From the wake of the PMU until the clock is stable. */
enum { RC_OVERHEAD_US = 3500, XTAL_OVERHEAD_US = 1500 };

/* What a sleep has to last besides the overhead. */
enum { SAVE_MARGIN_US = 1150, SLEEP_MARGIN_US = 1500, WAKE_MARGIN_US = 1500 };

static void rc_start(void)
{
    p33_tx_1byte(P3_LRC_CON0, 0x41);
    p33_tx_1byte(P3_LRC_CON1, 0x3e);
    rc_state.enabled = 1;
    rc_state.source = true;
    rc_state.average = 1;
    if (!(JL_LRCT->CON & RC_COUNT_ENABLE))
        rc_timer_enable(true);
    request_irq(IRQ_LRCT_IDX, 2, rc_timer_irq, 0);
    rc_state.ready = rc_calibrate;
}

static void set_clock(uint32_t overhead_us, uint8_t code)
{
    low_power_hdl.overhead_us = overhead_us;
    p33_tx_1byte(P3_PMU_CON1, code);
    p33_tx_1byte(P3_LP_TMR0_CLK, code);
}

/* Publish the clock that is in use from now on. Returns its rate in Hz. */
static uint32_t activate_source(uint8_t source)
{
    low_power_hdl.active_source = source;
    if (source == OSC_TYPE_BT_OSC)
        return low_power_hdl.oscillator_hz;
    return source == OSC_TYPE_LRC ? rc_state.frequency : 0;
}

void select_sleep_clock(const PowerConfig *startup)
{
    sleep_clock_set(startup ? low_power_hdl.oscillator_hz : activate_source(low_power_hdl.source));
    if (startup)
        flash_route();
    if (low_power_hdl.source == OSC_TYPE_BT_OSC)
        low_power_hdl.frequency >>= XTAL_DIVIDER_SHIFT;
    if (startup) {
        low_power_hdl.delay_scale = startup->delay_scale;
        low_power_hdl.shunt = 0;
    }

    p33_tx_1byte(P3_PMU_CON0, 9);
    if (startup) {
        /* Bits 10 and 15 are KEEP_CLOCKS. */
        JL_P33->PMU_CON &= ~(1u << 8);
        JL_P33->PMU_CON |= 1u << 13;
        JL_P33->PMU_CON &= ~(1u << 12);
        JL_P33->PMU_CON |= 1u << 10;
        JL_P33->PMU_CON |= 1u << 15;
    }
    /* Live RC selection reuses the running calibration timer. Only
     * boot installs its interrupt and initializes the sample history. */
    if (low_power_hdl.source == OSC_TYPE_BT_OSC) {
        set_clock(XTAL_OVERHEAD_US, CLOCK_CODE_SYSTEM_XTAL);
    } else if (low_power_hdl.source == OSC_TYPE_RTC) {
        set_clock(XTAL_OVERHEAD_US, CLOCK_CODE_LOW_SPEED_XTAL);
    } else if (low_power_hdl.source == OSC_TYPE_LRC) {
        set_clock(low_power_hdl.startup_us + RC_OVERHEAD_US, CLOCK_CODE_RC);
        if (startup)
            rc_start();
    }
    if (startup) {
        if (low_power_hdl.source != OSC_TYPE_RTC)
            p33_tx_1byte(P3_OSL_CON, 0);
        p33_tx_1byte(R3_PR_DIE, 0);
    }
    p33_tx_1byte(P3_PMU_CON2, 3);
    low_power_hdl.overhead = __tcnt_us(low_power_hdl.overhead_us);
    if (startup) {
        low_power_hdl.preparation = __tcnt_us(1);
        p33_tx_1byte(P3_LP_PRP0, low_power_hdl.preparation >> 8);
        p33_tx_1byte(P3_LP_PRP1, low_power_hdl.preparation);
    }
    /* Round up each interval independently, including both margins. */
    low_power_hdl.minimum =
        low_power_hdl.preparation + low_power_hdl.overhead + __tcnt_us(SAVE_MARGIN_US);
    low_power_hdl.minimum += __tcnt_us(SLEEP_MARGIN_US);
    low_power_hdl.minimum += __tcnt_us(WAKE_MARGIN_US);
}
