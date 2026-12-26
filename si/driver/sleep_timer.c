#include "driver/sleep_timer.h"
#include "driver/p33.h"
#include "driver/power.h"

enum { SECOND_US = 1000000 };

bool sleep_timer_active(unsigned index)
{
    return (p33_read(P3_PMU_CON5) & (index ? TIMER_SYSTEM : TIMER_CLIENTS)) != 0;
}

uint32_t sleep_timer_remaining(void)
{
    uint32_t elapsed = p33_read_counter(TIMER_CLIENTS);
    return p33_read_period(P3_LP_PRD00) - elapsed;
}

bool sleep_timer_set(uint8_t address, uint32_t usec)
{
    uint32_t period = (uint64_t)power.frequency * usec / SECOND_US;
    if (period < power.minimum)
        return false;

    /* Start clock recovery before the deadline. The three stabilization
     * delays are encoded as exponents in the board power configuration. */
    uint32_t wake = period - power.overhead;
    for (unsigned i = 0; i < sizeof power.stabilization; i++)
        wake -= 1u << power.stabilization[i];
    p33_program_timer(address, wake, period);
    return true;
}

uint32_t sleep_timer_usec(uint32_t cycles)
{
    return (uint64_t)cycles * SECOND_US / power.frequency;
}

uint32_t sleep_timer_period(uint8_t address)
{
    return sleep_timer_usec(p33_read_period(address));
}

uint32_t sleep_timer_elapsed(uint8_t select)
{
    return sleep_timer_usec(p33_read_counter(select));
}

uint64_t sleep_timer_cycles(uint32_t usec)
{
    uint64_t product = (uint64_t)power.frequency * usec;
    return product / SECOND_US + (product % SECOND_US != 0);
}
