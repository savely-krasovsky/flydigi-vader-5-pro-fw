#include "driver/clock.h"
#include "driver/clock_lookup.h"
#include "driver/br23.h"
#include "driver/clock_plan.h"
#include "driver/p33.h"
#include "system/timer_clock.h"
#include "system/timer_clock_config.h"
#include "system/tick.h"

/* The early clock setup publishes the rates in Hz. */
uint32_t system_rate, peripheral_rate, timer_rate;

int clock_rate(const char *name) __attribute__((alias("clock_lookup")));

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

const ClockClient clock_clients[] = {
    {board_clock_stop, board_clock_restart},
    {io_clock_stop, io_clock_restart},
    {timer_clock_stop, timer_clock_restart},
    {tick_stop, tick_restart},
};

void timer_clock_stop(void)
{
    TIMER1->control = 0;
}

void timer_clock_restart(void)
{
    TIMER1->control = timer_setup();
}
