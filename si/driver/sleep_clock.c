#include "driver/sleep_clock.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/p33_bus.h"
#include "driver/power_state.h"
#include "driver/rc_state.h"
#include "kernel/arithmetic.h"

RcClock rc_state;

/* RC_CONTROL */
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
    power.frequency = hz;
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
    power.stabilization[0] = power.stabilization[1] = power.stabilization[2] =
        power.stabilization[3] = power.stabilization[4] = settle;
    power.stabilization[5] = delay_exponent((uint16_t)cycles);
    cycles = divide(LAST_DELAY_NS, period_ns);
    power.stabilization[6] = delay_exponent((uint16_t)cycles);

    const uint8_t *delay = power.stabilization;
    P33_BEGIN(P3_LP_STB0_STB1, P33_WRITE);
    p33_transfer(delay[0] | delay[1] << 4);
    p33_transfer(delay[2] | delay[3] << 4);
    p33_transfer(delay[4] | delay[5] << 4);
    p33_transfer(delay[6]);
    P33_END();
}

void rc_calibrate(void)
{
    if (!rc_state.enabled)
        return;
    unsigned period = rc_state.period;
    if (!period)
        p33_reset();
    /* NOLINTNEXTLINE(clang-analyzer-core.DivideZero): the reset ends this */
    unsigned hz = ((uint64_t)RC_PERIODS << rc_state.source) * PLL_HZ / period;
    rc_state.frequency = hz;
    sleep_clock_set(hz);
}

void rc_timer_enable(bool enable)
{
    if (!rc_state.enabled)
        return;
    RC_CONTROL |= RC_CLEAR_PENDING;
    RC_CONTROL = 0;
    if (enable) {
        RC_CONTROL = (RC_CONTROL & ~RC_SELECT_MASK) | (rc_state.source ? RC_SELECT : 0);
        RC_CONTROL |= RC_COUNT_ENABLE;
    }
}

INTERRUPT void rc_timer_irq(void)
{
    unsigned measure = RC_COUNT;
    if (measure) {
        uint32_t *samples = &rc_state.history[1];
        uint8_t count = rc_state.average ? RC_SAMPLES : 0;
        if (samples[0]) {
            for (uint8_t i = 0; i < count - 1; ++i)
                samples[i] = samples[i + 1];
            /* Disabled averaging selects the word before the window.
             * That word shares storage with the TWS transmit queue. */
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

const RcClock *rc_clock(void)
{
    return &rc_state;
}
