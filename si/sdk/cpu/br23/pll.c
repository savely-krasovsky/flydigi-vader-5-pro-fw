#include "cpu/br23/pll.h"
#include "driver/br23.h"
#include "cpu/br23/clock_plan.h"
#include "driver/p33.h"

enum {
    PLL_OUTPUT_107 = 1u << 28,
    PLL_OUTPUT_137 = 1u << 27,
    PLL_OUTPUT_192 = 1u << 26,
    PLL_OUTPUT_320 = 1u << 25,
    PLL_OUTPUT_480 = 1u << 24
};

void pll_voltage(void)
{
    if (scale_voltage)
        SYSVDD_VOL_SEL(system_voltage[clock_profile]);
    else
        SYSVDD_VOL_SEL(SYSVDD_VOL_SEL_084V);
    VDC13_VOL_SEL(VDC13_VOL_SEL_130V);
}

void pll_select(void)
{
    if (pll_rate == UINT32_MAX)
        return;
    JL_CLOCK->CLK_CON2 = (JL_CLOCK->CLK_CON2 & ~3u) | (pll_source & 3);
    JL_CLOCK->CLK_CON2 = (JL_CLOCK->CLK_CON2 & ~0x3cu) | (pll_divider & 15) << 2;
}

void pll_outputs_enable(void)
{
    /* The output gates follow six reads of the selector register. */
    (void)JL_CLOCK->CLK_CON2;
    (void)JL_CLOCK->CLK_CON2;
    (void)JL_CLOCK->CLK_CON2;
    (void)JL_CLOCK->CLK_CON2;
    (void)JL_CLOCK->CLK_CON2;
    (void)JL_CLOCK->CLK_CON2;
    JL_CLOCK->PLL_CON1 |= PLL_OUTPUT_107;
    JL_CLOCK->PLL_CON1 |= PLL_OUTPUT_137;
    JL_CLOCK->PLL_CON1 |= PLL_OUTPUT_192;
    JL_CLOCK->PLL_CON1 |= PLL_OUTPUT_320;
    JL_CLOCK->PLL_CON1 |= PLL_OUTPUT_480;
}
