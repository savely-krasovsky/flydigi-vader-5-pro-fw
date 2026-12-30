#include "cpu/br23/clock_boot.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/clock.h"
#include "cpu/br23/clock_plan.h"
#include "driver/p33.h"
#include "kernel/timer_clock.h"

/* ram.ld places this section. Each divider has a word of its own. */
#pragma bss_seg(".clock_bss")
uint32_t pll_rate;
_Alignas(uint32_t) uint8_t source_divider, flash_divider;
_Alignas(uint32_t) uint16_t system_divider;
_Alignas(uint32_t) uint8_t peripheral_divider, pll_source, pll_divider;

/* SI keeps the diagnostic register reads with the logger disabled. */
void clock_dump(void)
{
    (void)JL_SYSTEM->CHIP_ID;
    p33_rx_1byte(P3_ANA_CON9);
    p33_rx_1byte(P3_ANA_CON6);
    (void)JL_SFC->CON;
    (void)JL_SFC->QUCNT;
    (void)JL_DSP->CON;
}

/* The board and its pins do not depend on the system clock. */
static void board_clock_stop(void) {}
static void board_clock_restart(void) {}
static void io_clock_stop(void) {}
static void io_clock_restart(void) {}

CLOCK_CRITICAL_HANDLE_REG(board, board_clock_stop, board_clock_restart);
CLOCK_CRITICAL_HANDLE_REG(io, io_clock_stop, io_clock_restart);

void timer_clock_stop(void)
{
    JL_TIMER1->CON = 0;
}

void timer_clock_restart(void)
{
    JL_TIMER1->CON = timer_setup();
}

CLOCK_CRITICAL_HANDLE_REG(timer, timer_clock_stop, timer_clock_restart);
