#include "cpu/br23/sleep_clock.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "cpu/br23/p33_bus.h"
#include "cpu/br23/power_state.h"
#include "cpu/br23/rc_state.h"
#include "kernel/arithmetic.h"

RcClock rc_state;

/* JL_LRCT->CON */
enum { RC_SELECT = 1u << 1, RC_SELECT_MASK = 0x3e, RC_CLEAR_PENDING = 1u << 6 };

enum { RC_SAMPLES = 20 };

/* The timer counts the 480 MHz output of the PLL over 32 periods of the
 * slower source, or 64 of the faster one. */
enum { PLL_HZ = 480000000, RC_PERIODS = 32 };

/* Delays of the PMU while the supplies settle. */
enum { SHORT_DELAY_NS = 10000, LONG_DELAY_NS = 1000000, LAST_DELAY_NS = 100000 };

/* Each P33 delay is a four-bit exponent in low-power clock cycles. */
static uint8_t delay_exponent(uint32_t cycles)
{
    for (uint16_t exponent = 15; exponent > 1; --exponent) {
        if (cycles > (uint16_t)(1u << (exponent - 1)))
            return exponent;
    }
    return cycles > 1;
}

void sleep_clock_set(uint32_t hz)
{
    low_power_hdl.frequency = hz;
    /* Only the crystal is faster than 1 MHz. */
    uint32_t rate = hz >> (hz > 1000000 ? XTAL_DIVIDER_SHIFT : 0);
    /* The sleep source can briefly be stopped. The period and all three delays
     * are then zero. */
    uint32_t period_ns = divide(1000000000u, rate);
    uint32_t cycles = divide(SHORT_DELAY_NS, period_ns);
    /* The short delay always fits. The longer delays use the low 16 bits of
     * the quotient, even at the fastest rates. */
    uint8_t settle = delay_exponent(cycles);
    cycles = divide(LONG_DELAY_NS, period_ns);
    low_power_hdl.stabilization[0] = low_power_hdl.stabilization[1] =
        low_power_hdl.stabilization[2] = low_power_hdl.stabilization[3] =
            low_power_hdl.stabilization[4] = settle;
    low_power_hdl.stabilization[5] = delay_exponent((uint16_t)cycles);
    cycles = divide(LAST_DELAY_NS, period_ns);
    low_power_hdl.stabilization[6] = delay_exponent((uint16_t)cycles);

    const uint8_t *delay = low_power_hdl.stabilization;
    p33_write_begin(P3_LP_STB0_STB1);
    p33_buf(delay[0] | delay[1] << 4);
    p33_buf(delay[2] | delay[3] << 4);
    p33_buf(delay[4] | delay[5] << 4);
    p33_buf(delay[6]);
    p33_cs_l;
}

void rc_calibrate(void)
{
    if (!rc_state.enabled)
        return;
    unsigned period = rc_state.period;
    if (!period)
        p33_soft_reset();
    /* NOLINTNEXTLINE(clang-analyzer-core.DivideZero): the reset ends this */
    unsigned hz = ((uint64_t)RC_PERIODS << rc_state.source) * PLL_HZ / period;
    rc_state.frequency = hz;
    sleep_clock_set(hz);
}

void rc_timer_enable(bool enable)
{
    if (!rc_state.enabled)
        return;
    JL_LRCT->CON |= RC_CLEAR_PENDING;
    JL_LRCT->CON = 0;
    if (enable) {
        JL_LRCT->CON = (JL_LRCT->CON & ~RC_SELECT_MASK) | (rc_state.source ? RC_SELECT : 0);
        JL_LRCT->CON |= RC_COUNT_ENABLE;
    }
}

INTERRUPT void rc_timer_irq(void)
{
    unsigned measure = JL_LRCT->NUM;
    if (measure) {
        uint32_t *samples = &rc_state.history[1];
        uint8_t count = rc_state.average ? RC_SAMPLES : 0;
        if (samples[0]) {
            for (uint8_t i = 0; i < count - 1; ++i)
                samples[i] = samples[i + 1];
            /* Without averaging this is history[0], the word before the window. */
            samples[count - 1] = measure;
        } else {
            for (int i = 0; i < count; ++i)
                samples[i] = measure;
        }
        unsigned total = 0;
        for (int i = 0; i < count; ++i)
            total += samples[i];
        rc_state.period = total / RC_SAMPLES;
        if (rc_state.warmup < RC_SAMPLES && rc_state.ready && ++rc_state.warmup == RC_SAMPLES) {
            rc_state.warmup = UINT8_MAX;
            rc_calibrate();
            rc_state.ready = NULL;
        }
    }
    rc_timer_enable(true);
}

int32_t low_power_trace_drift(uint32_t usec)
{
    if (!rc_state.enabled)
        return 0;

    /* The LRCT measures PLL cycles over a group of RC periods. */
    unsigned periods = RC_PERIODS << rc_state.source;
    unsigned hz = rc_state.frequency;
    unsigned group_us = periods * 1000000u;
    uint32_t groups = (uint64_t)hz * usec / group_us;
    uint32_t expected = (uint64_t)periods * PLL_HZ / hz;
    int32_t drift = (int32_t)((rc_state.period - expected) * groups) / (PLL_HZ / 1000000);

    /* SI counts whole 12.5 ms intervals before applying the 2.5 us bias. */
    uint32_t intervals = usec / 12500;
    return (int32_t)(drift - (intervals - 2.5));
}
