#include "driver/clock.h"
#include "driver/br23.h"
#include "driver/clock_plan.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/pll.h"
#include "reconstruction/literals.h"
#include "system/interrupt.h"
#include "system/timer_clock.h"
#include "system/tick.h"
#include <string.h>

/* The early clock setup publishes the rates in Hz. */
uint32_t system_rate, peripheral_rate, timer_rate;
static const char system_clock[] = "sys";
static const char lsb_clock_name[] = "lsb";
static const char sd_clock_name[] = "sd";
static const char spi_clock_name[] = "spi";
static const char adc_clock_name[] = "adc";
static const char mcpwm_clock_name[] = "mcpwm";
static const char timer_clock_name[] = "timer";

unsigned clock_rate(const char *name)
{
    enum { NO_CLOCK = -22 };
    if (!strcmp(name, system_clock))
        return system_rate;
    if (!strcmp(name, lsb_clock_name))
        return peripheral_rate;
    if (!strcmp(name, shared_literals.uart) || !strcmp(name, timer_clock_name))
        return timer_rate;
    if (!strcmp(name, sd_clock_name) || !strcmp(name, spi_clock_name) ||
        !strcmp(name, adc_clock_name) || !strcmp(name, mcpwm_clock_name) ||
        !strcmp(name, shared_literals.plnk))
        return peripheral_rate;
    return NO_CLOCK;
}

enum {
    MAIN_SELECT = 7u << 6,
    MAIN_RC = 4u << 6,
    RC_ENABLE = 1u << 1,
    TIMER_CLEAR = 1u << 14,
    TIMER_PENDING = 1u << 15,
    CRYSTAL = 24000000,
    BOOT_FREQUENCY = 192000000
};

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

static bool plan_frequency(unsigned hz)
{
    clock_select_profile(hz);
    pll_rate = clock_target(hz);
    if (pll_rate != UINT32_MAX)
        clock_find_pll(pll_rate);
    if (pll_rate == UINT32_MAX)
        return false;
    clock_plan(pll_rate, hz);
    return true;
}

void clock_start(void)
{
    flash_clock_limit();
    read_trim();
    CLOCK_CONTROL0 &= ~(3u << 4);
    timer_rate = CRYSTAL;
    plan_frequency(BOOT_FREQUENCY);

    critical_enter();
    CLOCK_CONTROL0 &= ~(3u << 2);
    CLOCK_CONTROL0 |= RC_ENABLE;
    delay(100);
    CLOCK_CONTROL0 &= ~MAIN_SELECT;
    pll_voltage();
    pll_start();
    pll_apply_dividers();
    CLOCK_CONTROL0 |= MAIN_SELECT;
    interrupt_unlock();

    /* UART runs from the crystal, audio from its default input. */
    CLOCK_CONTROL1 = (CLOCK_CONTROL1 & ~(3u << 10)) | (1u << 10);
    CLOCK_CONTROL1 &= ~(3u << 2);
}

void clock_read_status(void)
{
    (void)CHIP_ID;
    p33_read(P3_ANA_CON9);
    p33_read(P3_ANA_CON6);
    (void)SFC->control;
    (void)SFC->queued;
    (void)CACHE_CONTROL;
}

typedef struct {
    void (*stop)(void);
    void (*restart)(void);
} ClockClient;

_Static_assert(sizeof(ClockClient) == 8, "clock change callbacks");

/* The first two registered clients have empty callbacks on SI. */
static void board_clock_stop(void) {}
static void board_clock_restart(void) {}
static void io_clock_stop(void) {}
static void io_clock_restart(void) {}

static const ClockClient clock_clients[] = {
    {board_clock_stop, board_clock_restart},
    {io_clock_stop, io_clock_restart},
    {timer_clock_stop, timer_clock_restart},
    {tick_stop, tick_restart},
};

static unsigned requested_rate;

void clock_set(const char *name, unsigned hz)
{
    if (strcmp(name, system_clock) || requested_rate == hz)
        return;

    const ClockClient *end = clock_clients + sizeof clock_clients / sizeof *clock_clients;
    for (const ClockClient *client = clock_clients; client < end; ++client)
        client->stop();
    if (pll_rate && plan_frequency(hz)) {
        critical_enter();
        CLOCK_CONTROL0 &= ~(3u << 2);
        CLOCK_CONTROL0 = (CLOCK_CONTROL0 & ~MAIN_SELECT) | MAIN_RC;
        pll_voltage();
        pll_select();
        pll_outputs_enable();
        pll_apply_dividers();
        CLOCK_CONTROL0 |= MAIN_SELECT;
        interrupt_unlock();
    }
    for (const ClockClient *client = clock_clients; client < end; ++client)
        client->restart();
    p33_read(P3_ANA_CON9);
    p33_read(P3_ANA_CON6);
    requested_rate = hz;
}
