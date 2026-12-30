#include "cpu/br23/sleep_timer.h"
#include "cpu/br23/p33_bus.h"
#include "cpu/br23/power_state.h"

enum { SECOND_US = 1000000 };

uint32_t sleep_timer_remaining(void)
{
    return __hw_nv_timer_get_time(TIMER_CLIENTS, P3_LP_PRD00);
}

/* SI programs the wake timestamp in one burst. The Soundbox setter flips
 * the top bit in a separate P33 transaction after dropping the IRQ lock. */
bool sleep_timer_set(uint8_t address, uint32_t usec)
{
    uint32_t period = (uint64_t)low_power_hdl.frequency * usec / SECOND_US;
    if (period < low_power_hdl.minimum)
        return false;

    /* Start clock recovery before the deadline. The three stabilization
     * delays are encoded as exponents in the board power configuration. */
    p33_write_begin(address);
    uint32_t wake = period - low_power_hdl.overhead;
    wake -= 1u << low_power_hdl.stabilization[4];
    wake -= 1u << low_power_hdl.stabilization[5];
    wake -= 1u << low_power_hdl.stabilization[6];
    P33_WRITE_WORD(wake);
    P33_WRITE_WORD(period);
    p33_cs_l;
    return true;
}
