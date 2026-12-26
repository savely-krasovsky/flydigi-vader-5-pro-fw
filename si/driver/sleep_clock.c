#include "driver/sleep_clock.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "reconstruction/ram.h"

enum { CLEAR_PENDING = 1u << 6, RC_SAMPLES = 20 };

/* Each P33 delay is a four-bit exponent in low-power clock cycles. */
static uint8_t delay_exponent(uint16_t cycles)
{
    for (unsigned exponent = 15; exponent > 1; --exponent)
        if (cycles > (1u << (exponent - 1)))
            return exponent;
    return cycles > 1;
}

void sleep_clock_set(uint32_t hz)
{
    power.frequency = hz;
    unsigned rate = hz > 1000000 ? hz >> 6 : hz;
    /* Source 1 can supply zero on a clock change. The original divider
     * then produces zero delays in emulation. Keep that result defined. */
    unsigned period_ns = rate ? 1000000000u / rate : UINT32_MAX;
    unsigned settle = delay_exponent(10000 / period_ns);
    for (unsigned i = 0; i < 5; ++i)
        power.stabilization[i] = settle;
    power.stabilization[5] = delay_exponent(1000000 / period_ns);
    power.stabilization[6] = delay_exponent(100000 / period_ns);
    p33_set_delays(power.stabilization);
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

void rc_timer_enable(bool enable)
{
    if (!controller.rc_enabled)
        return;
    RC_CONTROL |= CLEAR_PENDING;
    RC_CONTROL = 0;
    if (enable) {
        RC_CONTROL = (RC_CONTROL & ~0x3eu) | ((controller.rc_source & 1u) << 1);
        RC_CONTROL |= 1;
    }
}

INTERRUPT void rc_timer_irq(void)
{
    unsigned measure = RC_COUNT;
    if (measure) {
        uint32_t *samples = controller.rc_samples;
        unsigned count = controller.rc_average ? RC_SAMPLES : 0;
        if (samples[0]) {
            for (unsigned i = 1; i < count; ++i)
                samples[i - 1] = samples[i];
            if (count)
                samples[count - 1] = measure;
            else
                /* With averaging disabled the store precedes the window. */
                controller.rc_last = measure;
        } else {
            for (unsigned i = 0; i < count; ++i)
                samples[i] = measure;
        }
        unsigned total = 0;
        for (unsigned i = 0; i < count; ++i)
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
