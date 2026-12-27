#include "driver/pll.h"
#include "driver/br23.h"
#include "driver/clock_plan.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/sfc_bus.h"
#include "system/interrupt.h"

enum {
    PLL_OUTPUT_107 = 1u << 28,
    PLL_OUTPUT_137 = 1u << 27,
    PLL_OUTPUT_192 = 1u << 26,
    PLL_OUTPUT_320 = 1u << 25,
    PLL_OUTPUT_480 = 1u << 24
};

void clock_select_profile(unsigned hz)
{
    if (!scale_voltage) {
        clock_profile = CLOCK_PROFILES - 1;
        return;
    }
    int profile;
    for (profile = 0; profile < CLOCK_PROFILES; ++profile) {
        if (clock_limits[profile].system >= hz)
            break;
    }
    clock_profile = profile == CLOCK_PROFILES ? CLOCK_PROFILES - 1 : profile;
}

void pll_voltage(void)
{
    if (scale_voltage)
        p33_update(P3_ANA_CON9, 0, 4, system_voltage[clock_profile]);
    else
        p33_update(P3_ANA_CON9, 0, 4, 0);
    p33_update(P3_ANA_CON6, 0, 3, 5);
}

void pll_select(void)
{
    if (pll_rate == UINT32_MAX)
        return;
    CLOCK_CONTROL2 = (CLOCK_CONTROL2 & ~3u) | (pll_source & 3);
    CLOCK_CONTROL2 = (CLOCK_CONTROL2 & ~0x3cu) | (pll_divider & 15) << 2;
}

void pll_outputs_enable(void)
{
    /* The output gates follow six reads of the selector register. */
    (void)CLOCK_CONTROL2;
    (void)CLOCK_CONTROL2;
    (void)CLOCK_CONTROL2;
    (void)CLOCK_CONTROL2;
    (void)CLOCK_CONTROL2;
    (void)CLOCK_CONTROL2;
    PLL_CONTROL1 |= PLL_OUTPUT_107;
    PLL_CONTROL1 |= PLL_OUTPUT_137;
    PLL_CONTROL1 |= PLL_OUTPUT_192;
    PLL_CONTROL1 |= PLL_OUTPUT_320;
    PLL_CONTROL1 |= PLL_OUTPUT_480;
}

/* ramcode.ld places this routine in internal RAM. LTO must not inline
 * the flash-off interval into pll_apply_dividers, which runs from flash. */
__attribute__((noinline)) void sfc_set_rate(uint8_t divider)
{
    critical_enter();
    sfc_stop();
    SFC->divider = divider;
    SFC->control |= SFC_ENABLE;
    interrupt_unlock();
}
