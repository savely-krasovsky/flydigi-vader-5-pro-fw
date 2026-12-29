#include "cpu/br23/sleep_timer.h"
#include "driver/p33.h"
#include "cpu/br23/p33_bus.h"
#include "cpu/br23/power_state.h"

enum { SECOND_US = 1000000 };

bool sleep_timer_active(unsigned index)
{
    return (p33_read(P3_PMU_CON5) & (index ? TIMER_SYSTEM : TIMER_CLIENTS)) != 0;
}

uint32_t sleep_timer_remaining(void)
{
    uint32_t elapsed;
    P33_BEGIN(P3_LP_CNTRD0, P33_SET);
    p33_transfer(TIMER_CLIENTS);
    p33_transfer(0);
    P33_READ_WORD(elapsed);
    P33_END();

    uint32_t period;
    P33_BEGIN(P3_LP_PRD00, P33_READ);
    P33_READ_WORD(period);
    P33_END();
    return period - elapsed;
}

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

uint32_t sleep_timer_usec(uint32_t cycles)
{
    return (uint64_t)cycles * SECOND_US / power.frequency;
}

uint32_t sleep_timer_period(uint8_t address)
{
    uint32_t period;
    P33_BEGIN(address, P33_READ);
    P33_READ_WORD(period);
    P33_END();
    return sleep_timer_usec(period);
}
