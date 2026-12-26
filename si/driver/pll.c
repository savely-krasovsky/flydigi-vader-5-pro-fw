#include "driver/pll.h"
#include "driver/br23.h"
#include "driver/clock_plan.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/sfc_bus.h"
#include "system/interrupt.h"

enum {
    PLL_ENABLE = 1u,
    PLL_RELEASE = 1u << 1,
    PLL_OUTPUT_107 = 1u << 28,
    PLL_OUTPUT_137 = 1u << 27,
    PLL_OUTPUT_192 = 1u << 26,
    PLL_OUTPUT_320 = 1u << 25,
    PLL_OUTPUT_480 = 1u << 24
};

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

void pll_apply_dividers(void)
{
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~0x7000u) | (source_divider & 7) << 12;
    sfc_set_rate(flash_divider);
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~0xffu) | (system_divider & 0xff);
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~0x700u) | (peripheral_divider & 7) << 8;
}

void pll_start(void)
{
    /* Reference, phase detector, charge pump and loop filter. */
    PLL_CONTROL &= ~(3u << 16);
    PLL_CONTROL = (PLL_CONTROL & ~(3u << 22)) | (1u << 22);
    PLL_CONTROL = (PLL_CONTROL & ~(7u << 24)) | (5u << 24);
    PLL_CONTROL = (PLL_CONTROL & ~(7u << 27)) | (2u << 27);
    PLL_CONTROL1 &= ~(1u << 15);
    PLL_CONTROL1 |= 3u << 20;
    PLL_CONTROL1 = (PLL_CONTROL1 & ~(7u << 12)) | (3u << 12);

    /* Hold the PLL in reset while programming the feedback divider. */
    PLL_CONTROL &= ~PLL_ENABLE;
    PLL_CONTROL &= ~PLL_RELEASE;
    PLL_CONTROL1 = (PLL_CONTROL1 & ~(3u << 22)) | (2u << 22);
    PLL_CONTROL &= ~(127u << 2);
    PLL_CONTROL1 = (PLL_CONTROL1 & ~0xfffu) | 38;
    pll_select();
    CLOCK_CONTROL2 |= 1u << 6;
    CLOCK_CONTROL2 &= ~(1u << 7);
    pll_outputs_enable();
    PLL_CONTROL |= PLL_ENABLE;
    delay(1);
    PLL_CONTROL |= PLL_RELEASE;
    delay(20);
}
