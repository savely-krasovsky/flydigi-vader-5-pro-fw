#include "base/jieli.h"
#include <asm/clock.h>
#include <asm/power_interface.h>
#include "driver/br23.h"
#include "driver/clock.h"
#include "cpu/br23/clock_plan.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "cpu/br23/pll.h"
#include "cpu/br23/sfc.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"

/* JL_CLOCK->PLL_CON and JL_CLOCK->PLL_CON1 */
enum { PLL_ENABLE = 1u << 0, PLL_RELEASE = 1u << 1, PLL_BYPASS_LDO = 1u << 15 };

enum { PLL_HZ = 480000000, SLOW_FLASH_HZ = 50000000 };

/* Digital audio clock selection in JL_CLOCK->CLK_CON2. */
enum { AUDIO_LINK_ENABLE = 1u << 6, AUDIO_LINK_FROM_480M = 1u << 7 };

_Alignas(uint32_t) bool scale_voltage;

/* The ROM leaves its read mode in the flash controller. With four data lines
 * every voltage profile needs the slower serial clock. */
static void flash_clock_limit(void)
{
    switch (sfc_read_mode()) {
        case NOR_QUAD_OUTPUT:
        case NOR_QUAD_IO:
        case NOR_QUAD_CONTINUOUS:
        case NOR_QUAD_RESERVED:
            for (unsigned i = 0; i < CLOCK_PROFILES; ++i)
                clock_limits[i].flash = SLOW_FLASH_HZ;
            break;
        default:
            break;
    }
}

/* Clock three words of the eFuse, 100 us each. */
static void read_trim(unsigned crystal_hz)
{
    enum { WORDS = 3, WORD_HZ = 10000, READ_ENABLE = 1u << 1 };
    for (unsigned i = 0; i < WORDS; i++) {
        p33_tx_1byte(P3_EFUSE_CON0, 0x40);
        p33_tx_1byte(P3_EFUSE_CON1, 0xc0 | READ_ENABLE | i << 2);
        JL_TIMER0->CON = TIMER_CLEAR;
        JL_TIMER0->CNT = 0;
        JL_TIMER0->PRD = crystal_hz / WORD_HZ;
        JL_TIMER0->CON = TIMER_COUNT;
        while (!(JL_TIMER0->CON & TIMER_ELAPSED)) {
        }
        JL_TIMER0->CON = TIMER_CLEAR;
        p33_rx_1byte(P3_EFUSE_RDAT);
        p33_and_1byte(P3_EFUSE_CON1, (uint8_t)~READ_ENABLE);
    }
}

static void pll_start(unsigned feedback)
{
    /* Reference, phase detector, charge pump and loop filter. */
    JL_CLOCK->PLL_CON &= ~(3u << 16);
    JL_CLOCK->PLL_CON = (JL_CLOCK->PLL_CON & ~(3u << 22)) | (1u << 22);
    JL_CLOCK->PLL_CON = (JL_CLOCK->PLL_CON & ~(7u << 24)) | (5u << 24);
    JL_CLOCK->PLL_CON = (JL_CLOCK->PLL_CON & ~(7u << 27)) | (2u << 27);
    JL_CLOCK->PLL_CON1 &= ~PLL_BYPASS_LDO;
    JL_CLOCK->PLL_CON1 |= 3u << 20;
    JL_CLOCK->PLL_CON1 = (JL_CLOCK->PLL_CON1 & ~(7u << 12)) | (3u << 12);

    /* Hold the PLL in reset while programming the feedback divider. */
    JL_CLOCK->PLL_CON &= ~PLL_ENABLE;
    JL_CLOCK->PLL_CON &= ~PLL_RELEASE;
    JL_CLOCK->PLL_CON1 = (JL_CLOCK->PLL_CON1 & ~(3u << 22)) | (2u << 22);
    JL_CLOCK->PLL_CON &= ~(127u << 2);
    JL_CLOCK->PLL_CON1 = (JL_CLOCK->PLL_CON1 & ~0xfffu) | feedback;
    pll_select();
    JL_CLOCK->CLK_CON2 |= AUDIO_LINK_ENABLE;
    JL_CLOCK->CLK_CON2 &= ~AUDIO_LINK_FROM_480M;
    pll_outputs_enable();
    JL_CLOCK->PLL_CON |= PLL_ENABLE;
    delay(1);
    JL_CLOCK->PLL_CON |= PLL_RELEASE;
    delay(20);
}

void clk_voltage_init(u8 mode, u8 voltage, u8 regulator)
{
    if (mode != CLOCK_MODE_ADAPTIVE || voltage != SYSVDD_VOL_SEL_126V || regulator != PWR_LDO15)
        cpu_assert_debug();
    scale_voltage = true;
}

int clk_early_init(u8 input, u32 crystal_hz, u32 system_hz)
{
    if (input != SYS_CLOCK_INPUT_PLL_BT_OSC || crystal_hz != board_clocks.crystal_hz ||
        system_hz != board_clocks.system_hz)
        cpu_assert_debug();

    /* The PLL multiplies half of the crystal. The register holds the factor
     * minus two. */
    unsigned feedback = PLL_HZ / (crystal_hz / 2) - 2;
    flash_clock_limit();
    read_trim(crystal_hz);
    JL_CLOCK->CLK_CON0 &= ~CLOCK_CRYSTAL_SOURCE;
    timer_rate = crystal_hz;
    clock_prepare(system_hz);

    critical_enter();
    JL_CLOCK->CLK_CON0 &= ~CLOCK_TEST_SOURCE;
    JL_CLOCK->CLK_CON0 |= CLOCK_RC_FAST;
    delay(100);
    JL_CLOCK->CLK_CON0 &= ~CLOCK_MAIN_SELECT;
    pll_voltage();
    pll_start(feedback);
    pll_apply_dividers();
    JL_CLOCK->CLK_CON0 |= CLOCK_MAIN_SELECT;
    local_irq_enable();

    /* UART runs from the crystal, audio from its default input. */
    JL_CLOCK->CLK_CON1 = (JL_CLOCK->CLK_CON1 & ~(3u << 10)) | (1u << 10);
    JL_CLOCK->CLK_CON1 &= ~(3u << 2);
    return 0;
}
