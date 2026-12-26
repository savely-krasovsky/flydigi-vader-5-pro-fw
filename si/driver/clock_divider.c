#include "driver/clock_plan.h"
#include "driver/p33.h"

/* Each register holds the divisor minus one. */
static uint8_t clock_divider(unsigned source, unsigned limit, unsigned maximum)
{
    uint8_t divider;
    for (divider = 0; divider <= maximum; ++divider)
        if (source / (divider + 1) <= limit)
            break;
    return divider;
}

uint8_t system_min_divider(unsigned hz)
{
    return clock_divider(hz, clock_limits[clock_profile].system, UINT8_MAX);
}

void clock_plan(unsigned source, unsigned hz)
{
    /* A zero request resets the chip through P33 before any division. */
    if (!hz)
        p33_reset();
    const ClockLimits *limits = &clock_limits[clock_profile];
    source_divider = clock_divider(source, limits->source, 7);
    source_rate = source / (source_divider + 1);
    flash_divider = clock_divider(source_rate, limits->flash, UINT8_MAX);
    uint8_t divide = source_rate / hz;
    if (divide)
        divide = (uint8_t)(divide - 1);
    uint8_t minimum = system_min_divider(source_rate);
    system_divider = divide > minimum ? divide : minimum;
    unsigned system = source_rate / (system_divider + 1);
    system_rate = system;
    peripheral_divider = clock_divider(system, limits->peripheral, 7);
    peripheral_rate = system / (peripheral_divider + 1);
}
