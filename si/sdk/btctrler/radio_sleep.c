#include "sdk/btctrler/sniff_window.h"
#include "kernel/interrupt.h"
#include "driver/wake_timer.h"
#include "driver/power.h"
#include "sdk/btctrler/radio_sleep.h"
#include "driver/rc_clock.h"

uint32_t radio_elapsed(uint32_t usec)
{
    int correction = 0;
    if (!power_source() && rc_clock()->enabled) {
        /* Convert the calibrated RC period error to microseconds. The
         * controller truncates the 12.5 ms count before applying the
         * 2.5 microsecond bias and converting back to a signed word. */
        unsigned shift = rc_clock()->source;
        unsigned hz = rc_clock()->frequency;
        uint32_t ticks = (uint64_t)hz * usec / (32000u << shift) / 1000;
        uint32_t expected = (UINT64_C(32) << shift) * 480000000 / hz;
        int32_t drift = (int32_t)((rc_clock()->period - expected) * ticks) / 480;
        uint32_t periods = usec / 12500;
        correction = (int)(drift - (periods - 2.5));
    }
    return usec + correction + radio_phase_us();
}

bool radio_all_sleeping(void)
{
    return classic_all_sniff() != 0;
}

void radio_rearm_sleep(void)
{
    critical_enter();
    sleep_timer_rearm();
    interrupt_unlock();
}

ListHead *radio_power_register(void *context, const PowerOps *ops)
{
    radio_rearm_sleep();
    return power_add_client(context, ops);
}
