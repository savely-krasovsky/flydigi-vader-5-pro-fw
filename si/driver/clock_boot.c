#include "driver/clock.h"
#include "driver/br23.h"
#include "driver/clock_plan.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/pll.h"
#include "system/interrupt.h"

#pragma code_seg(".text.clock.boot")

enum {
    PLL_ENABLE = 1u,
    PLL_RELEASE = 1u << 1,
    RC_ENABLE = 1u << 1,
    TIMER_CLEAR = 1u << 14,
    TIMER_PENDING = 1u << 15,
    CRYSTAL = 24000000,
    BOOT_FREQUENCY = 192000000
};

bool scale_voltage;

/* The ROM leaves the flash read mode in SFC_CON. Four modes require
 * the lower serial clock limit in every voltage profile. */
static void flash_clock_limit(void)
{
    switch ((SFC->control >> 8) & 15) {
        case 3:
        case 5:
        case 7:
        case 9:
            for (unsigned i = 0; i < CLOCK_PROFILES; ++i)
                clock_limits[i].flash = 50000000;
    }
}

static void read_trim(void)
{
    for (unsigned i = 0; i < 3; i++) {
        p33_write(P3_EFUSE_CON0, 0x40);
        p33_write(P3_EFUSE_CON1, 0xc2 | i << 2);
        TIMER0->control = TIMER_CLEAR;
        TIMER0->count = 0;
        TIMER0->period = CRYSTAL / 10000;
        TIMER0->control = 1;
        while (!(TIMER0->control & TIMER_PENDING)) {
        }
        TIMER0->control = TIMER_CLEAR;
        p33_read(P3_EFUSE_RDAT);
        p33_and(P3_EFUSE_CON1, 0xfd);
    }
}

static void pll_start(void)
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

void clock_enable_scaling(void)
{
    scale_voltage = true;
}

void clock_start(void)
{
    flash_clock_limit();
    read_trim();
    CLOCK_CONTROL0 &= ~(3u << 4);
    timer_rate = CRYSTAL;
    clock_prepare(BOOT_FREQUENCY);

    critical_enter();
    CLOCK_CONTROL0 &= ~(3u << 2);
    CLOCK_CONTROL0 |= RC_ENABLE;
    delay(100);
    CLOCK_CONTROL0 &= ~CLOCK_MAIN_SELECT;
    pll_voltage();
    pll_start();
    pll_apply_dividers();
    CLOCK_CONTROL0 |= CLOCK_MAIN_SELECT;
    interrupt_unlock();

    /* UART runs from the crystal, audio from its default input. */
    CLOCK_CONTROL1 = (CLOCK_CONTROL1 & ~(3u << 10)) | (1u << 10);
    CLOCK_CONTROL1 &= ~(3u << 2);
}
