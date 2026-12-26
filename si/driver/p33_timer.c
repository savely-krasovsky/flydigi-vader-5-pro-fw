#include "driver/p33.h"
#include "driver/p33_bus.h"

void p33_set_delays(const uint8_t delays[7])
{
    P33_BEGIN(P3_LP_STB0_STB1, P33_WRITE);
    for (unsigned i = 0; i < 6; i += 2)
        p33_transfer(delays[i] | delays[i + 1] << 4);
    p33_transfer(delays[6]);
    P33_END();
}
