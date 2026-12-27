#include "bluetooth/radio_sleep.h"
#include "bluetooth/baseband.h"
#include "reconstruction/ram.h"

uint32_t radio_elapsed(uint32_t usec)
{
    int correction = 0;
    if (!power.source && controller.rc_enabled) {
        /* Convert the calibrated RC period error to microseconds. The
         * controller truncates the 12.5 ms count before applying the
         * 2.5 microsecond bias and converting back to a signed word. */
        unsigned shift = controller.rc_source;
        unsigned hz = controller.rc_frequency;
        uint32_t ticks = (uint64_t)hz * usec / (32000u << shift) / 1000;
        uint32_t expected = (UINT64_C(32) << shift) * 480000000 / hz;
        int32_t drift = (int32_t)((controller.rc_period - expected) * ticks) / 480;
        correction = drift - (usec / 12500 - 2.5);
    }
    return usec + correction + radio_phase_us();
}

bool radio_all_sleeping(void)
{
    return classic_all_sniff() != 0;
}
