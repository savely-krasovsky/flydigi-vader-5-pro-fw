#include "driver/p33.h"
#include "driver/power_state.h"
#include "driver/sleep_clock.h"
#include "driver/sleep_source.h"
#include "driver/sleep_timer.h"
#include "kernel/interrupt.h"

void power_request_sleep(void)
{
    if (power.defer_sleep) {
        power.suspended = 1;
        return;
    }
    if (!(power.flags & 4) || power.clients.next == &power.clients)
        return;

    critical_enter();
    uint32_t timeout = power_timeout(&power.clients);
    if (!power.source)
        rc_calibrate();
    if (timeout > power.overhead_us + 1) {
        if (power.active_source != power.source)
            select_sleep_clock(false);
        /* Reprogramming a live counter is fatal in the original driver. */
        if (sleep_timer_active(0))
            for (;;) {
            }
        bool programmed = sleep_timer_set(P3_LP_RSC00, timeout);
        p33_write(P3_PMU_CON4, 1u << 5);
        if (programmed) {
            power.client_duration = sleep_timer_period(P3_LP_PRD00);
            power_suspend(&power.clients, power.client_duration);
        }
    }
    interrupt_unlock();
}
