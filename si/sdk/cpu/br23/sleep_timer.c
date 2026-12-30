#include "cpu/br23/sleep_timer.h"
#include "driver/p33.h"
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
    uint32_t period = (uint64_t)power.frequency * usec / SECOND_US;
    if (period < power.minimum)
        return false;

    /* Start clock recovery before the deadline. The three stabilization
     * delays are encoded as exponents in the board power configuration. */
    P33_BEGIN(address, P33_WRITE);
    uint32_t wake = period - power.overhead;
    wake -= 1u << power.stabilization[4];
    wake -= 1u << power.stabilization[5];
    wake -= 1u << power.stabilization[6];
    P33_WRITE_WORD(wake);
    P33_WRITE_WORD(period);
    P33_END();
    return true;
}

uint32_t __tus_cnt(uint32_t cycles)
{
    return (uint64_t)cycles * SECOND_US / power.frequency;
}
