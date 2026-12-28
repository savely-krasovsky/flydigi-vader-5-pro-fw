#include "driver/sleep_clock.h"
#include "driver/p33_bus.h"
#include "system/arithmetic.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "reconstruction/ram.h"

enum { RC_SELECT = 1u << 1, RC_SELECT_MASK = 0x3e, CLEAR_PENDING = 1u << 6, RC_SAMPLES = 20 };

/* Delay encoding, oscillator setup and calibration share short calls. */
#pragma code_seg(".text.power.clock")

/* Each P33 delay is a four-bit exponent in low-power clock cycles. */
static uint8_t delay_exponent(uint32_t cycles)
{
    for (uint16_t exponent = 15; exponent > 1; --exponent) {
        /* Keep the full count on the left of the unsigned comparison. */
        __asm__("" : "+r"(cycles));
        if (cycles > (uint16_t)(1u << (exponent - 1)))
            return exponent;
    }
    return cycles > 1;
}

void sleep_clock_set(uint32_t hz)
{
    power.frequency = hz;
    uint32_t rate = hz >> (hz > 1000000 ? 6 : 0);
    uint32_t period_ns, cycles;
    /* The sleep source can briefly be stopped. In that case the PI32v2
     * divider returns zero for both the period and all three delays. */
    PI32_DIVIDE(period_ns, 1000000000u, rate);
    PI32_DIVIDE(cycles, 10000, period_ns);
    /* The short delay always fits. The longer delays use the low
     * 16 bits of the hardware quotient, even at the fastest rates. */
    uint8_t settle = delay_exponent(cycles);
    PI32_DIVIDE(cycles, 1000000, period_ns);
    power.stabilization[0] = power.stabilization[1] = power.stabilization[2] =
        power.stabilization[3] = power.stabilization[4] = settle;
    power.stabilization[5] = delay_exponent((uint16_t)cycles);
    PI32_DIVIDE(cycles, 100000, period_ns);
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
    if (!controller.rc_enabled)
        return;
    unsigned period = controller.rc_period;
    if (!period)
        p33_reset();
    unsigned hz = (UINT64_C(32) << controller.rc_source) * 480000000 / period;
    controller.rc_frequency = hz;
    sleep_clock_set(hz);
}

#pragma code_seg(".text.power.rc")

void rc_timer_enable(bool enable)
{
    if (!controller.rc_enabled)
        return;
    RC_CONTROL |= CLEAR_PENDING;
    RC_CONTROL = 0;
    if (enable) {
        RC_CONTROL = (RC_CONTROL & ~RC_SELECT_MASK) | (controller.rc_source ? RC_SELECT : 0);
        RC_CONTROL |= 1;
    }
}

INTERRUPT void rc_timer_irq(void)
{
    unsigned measure = RC_COUNT;
    if (measure) {
        uint32_t *samples = &controller.rc_history[1];
        uint8_t count = controller.rc_average ? RC_SAMPLES : 0;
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
        controller.rc_period = total / RC_SAMPLES;

        if (controller.rc_warmup < RC_SAMPLES && controller.rc_ready &&
            ++controller.rc_warmup == RC_SAMPLES) {
            controller.rc_warmup = UINT8_MAX;
            rc_calibrate();
            controller.rc_ready = NULL;
        }
    }
    rc_timer_enable(true);
}
