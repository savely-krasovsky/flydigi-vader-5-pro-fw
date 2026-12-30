/* The battery level: the average it comes from, and the gap between the
 * voltages at which it rises and falls. */
#include "driver/cpu/br23/asm/adc_api.h"
#include "power/battery.h"
#include <assert.h>
#include <stdio.h>

enum { SAMPLES = 64, LEVELS = 5, EMPTY_MV = 3000, FULL_MV = 4200 };

static unsigned voltage, ripple;

/* Keep the requested window average even for millivolts between ADC steps. */
uint32_t adc_get_voltage(uint32_t channel)
{
    static unsigned call, remainder;
    assert(channel == AD_CH_VBAT);
    unsigned mv = (++call % 2 ? voltage + ripple : voltage - ripple) + remainder;
    remainder = mv % 4;
    return mv / 4;
}

static uint8_t level_at(unsigned mv)
{
    voltage = mv;
    for (unsigned i = 0; i < SAMPLES; ++i)
        battery_tick();
    return battery_state()->level;
}

static void check_codes(void)
{
    for (uint8_t level = 0; level < LEVELS; ++level) {
        battery_set_level(level);
        battery_tick();
        assert(battery_state()->code == level * 0x20);
    }
    /* The rest of the window, so that the next test starts a new one. */
    for (unsigned i = LEVELS; i < SAMPLES; ++i)
        battery_tick();
}

/* While the voltage goes one way, so does the level, one step at a time. */
static void sweep(unsigned from, unsigned to, unsigned changes[LEVELS])
{
    uint8_t level = level_at(from);
    int step = to > from ? 1 : -1;
    for (unsigned mv = from; mv != to; mv += step) {
        uint8_t next = level_at(mv);
        assert(next == level || next == level + step);
        if (next != level)
            changes[step > 0 ? next : level] = mv;
        level = next;
    }
}

static void check_hysteresis(void)
{
    unsigned rise[LEVELS] = {0}, fall[LEVELS] = {0};
    battery_set_level(0);
    sweep(EMPTY_MV, FULL_MV, rise);
    assert(battery_state()->level == LEVELS - 1);
    sweep(FULL_MV, EMPTY_MV, fall);
    assert(battery_state()->level == 0);
    /* A voltage that wavers about a threshold does not make the level flicker. */
    for (unsigned level = 1; level < LEVELS; ++level)
        assert(rise[level] >= fall[level] + 100);
}

static void check_average(void)
{
    battery_set_level(2);
    ripple = 500;
    assert(level_at(3750) == 2);
    ripple = 0;
}

static void check_low_windows(void)
{
    battery_set_level(0);
    level_at(FULL_MV);
    assert(battery_state()->low_windows == 0);
    battery_set_level(0);
    for (unsigned i = 1; i <= 3; ++i) {
        level_at(EMPTY_MV);
        assert(battery_state()->low_windows == i);
    }
    level_at(FULL_MV);
    assert(battery_state()->low_windows == 0);
}

int main(void)
{
    check_codes();
    check_hysteresis();
    check_average();
    check_low_windows();
    puts("Battery average, thresholds and codes passed");
}
