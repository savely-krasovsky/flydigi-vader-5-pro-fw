#include "input/sample.h"
#include "link/exchange.h"

unsigned sample_battery(void)
{
    return main_sample()->percent & 15;
}

unsigned sample_lt(void)
{
    return main_sample()->lt;
}

unsigned sample_rt(void)
{
    return main_sample()->rt;
}
