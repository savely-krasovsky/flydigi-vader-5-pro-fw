#include "driver/clock.h"
#include "driver/br23.h"
#include "driver/clock_client.h"
#include "driver/clock_plan.h"
#include "driver/p33.h"
#include "kernel/timer_clock.h"
#include "kernel/timer_clock_config.h"

/* BR23 keeps each divider in a word-aligned slot even for byte accesses. */
#pragma bss_seg(".clock_bss")
uint32_t pll_rate;
_Alignas(uint32_t) uint8_t source_divider, flash_divider;
_Alignas(uint32_t) uint16_t system_divider;
_Alignas(uint32_t) uint8_t peripheral_divider, pll_source, pll_divider;

void clock_read_status(void)
{
    (void)CHIP_ID;
    p33_read(P3_ANA_CON9);
    p33_read(P3_ANA_CON6);
    (void)SFC->control;
    (void)SFC->queued;
    (void)CACHE_CONTROL;
}

/* The first two registered clients have empty callbacks on SI. */
static void board_clock_stop(void) {}
static void board_clock_restart(void) {}
static void io_clock_stop(void) {}
static void io_clock_restart(void) {}

CLOCK_CRITICAL_HANDLE_REG(board, board_clock_stop, board_clock_restart);
CLOCK_CRITICAL_HANDLE_REG(io, io_clock_stop, io_clock_restart);

void timer_clock_stop(void)
{
    TIMER1->control = 0;
}

void timer_clock_restart(void)
{
    TIMER1->control = timer_setup();
}

CLOCK_CRITICAL_HANDLE_REG(timer, timer_clock_stop, timer_clock_restart);
