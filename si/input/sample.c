#include "input/sample.h"
#include "reconstruction/ram.h"

unsigned sample_battery(void)
{
    return controller.sample.percent & 15;
}

unsigned sample_lt(void)
{
    return controller.sample.lt;
}

unsigned sample_rt(void)
{
    return controller.sample.rt;
}
