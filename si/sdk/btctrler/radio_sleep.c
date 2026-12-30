#include "btctrler/sniff_window.h"
#include "kernel/interrupt.h"
#include "driver/wake_timer.h"
#include "driver/power.h"
#include "btctrler/radio_sleep.h"

uint32_t radio_elapsed(uint32_t usec)
{
    int32_t correction = power_source() == OSC_TYPE_LRC ? low_power_trace_drift(usec) : 0;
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
    local_irq_enable();
}

ListHead *radio_power_register(void *context, const PowerOps *ops)
{
    radio_rearm_sleep();
    return power_add_client(context, ops);
}
