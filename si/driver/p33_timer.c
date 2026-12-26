#include "driver/p33.h"
#include "driver/p33_bus.h"

/* PMU timer registers stream most significant byte first. The select
 * line stays asserted across a complete counter or wake/period pair. */
static uint32_t read_word(void)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; i++)
        value = (value << 8) | p33_transfer(0);
    return value;
}

static void write_word(uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) {
        p33_transfer(value >> 24);
        value <<= 8;
    }
}

uint32_t p33_read_period(uint8_t address)
{
    P33_BEGIN(address, P33_READ);
    uint32_t period = read_word();
    P33_END();
    return period;
}

uint32_t p33_read_counter(uint8_t select)
{
    P33_BEGIN(P3_LP_CNTRD0, P33_SET);
    p33_transfer(select);
    p33_transfer(0);
    uint32_t count = read_word();
    P33_END();
    return count;
}

void p33_program_timer(uint8_t address, uint32_t wake, uint32_t period)
{
    P33_BEGIN(address, P33_WRITE);
    write_word(wake);
    write_word(period);
    P33_END();
}

void p33_set_delays(const uint8_t delays[7])
{
    P33_BEGIN(P3_LP_STB0_STB1, P33_WRITE);
    for (unsigned i = 0; i < 6; i += 2)
        p33_transfer(delays[i] | delays[i + 1] << 4);
    p33_transfer(delays[6]);
    P33_END();
}
