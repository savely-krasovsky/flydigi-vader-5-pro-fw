#include "driver/p33.h"
#include "driver/power_state.h"
#include "driver/sleep_source.h"
#include "driver/sleep_timer.h"
#include "driver/standby.h"

void power_set_board(void (*enter)(unsigned stage), void (*exit)(uint32_t usec),
                     void (*power_off)(void))
{
    power.enter = enter;
    power.exit = exit;
    power.power_off = power_off;
    power.off_mode = 0;
}

uint8_t power_source(void)
{
    return power.source;
}

void power_set_source(uint8_t source)
{
    power.source = source;
}

uint8_t power_sleep_clock(void)
{
    return power.sleep_clock;
}

void power_start(void)
{
    power.flags = 0;
    power.sleep_clock = SYSTEM_XTAL;
    power.startup_us = 0;
    power.weak_level = 4;
    power.source = SYSTEM_XTAL;
    power.active_source = SYSTEM_XTAL;
    power.oscillator_hz = 24000000;
    select_sleep_clock(true);

    p33_write(P3_WLDO12_AUTO, 0xa0);
    p33_and(P3_VLD_KEEP, 0xfb);
    p33_update(P3_ANA_CON5, 0, 3, 6);
    p33_update(P3_ANA_CON5, 4, 2, 2);
    p33_read(P3_ANA_CON5);
    p33_read(P3_ANA_CON5);
    p33_or(P3_ANA_CON0, 0x80);
    p33_update(P3_ANA_KEEP, 0, 6, 0);
    p33_or(P3_ANA_CON2, 0x40);
    p33_and(P3_VLD_KEEP, 0xdf);
    p33_and(P3_ANA_CON1, 0xf7);
    standby_override(false);
    sleep_timer_start();
}
