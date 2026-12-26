#include "driver/clock_plan.h"

const uint8_t system_voltage[CLOCK_PROFILES] = {7, 8, 10, 12};

ClockLimits clock_limits[CLOCK_PROFILES] = {
    {96000000, 96000000, 32000000, 100000000, 32000000},
    {120000000, 120000000, 40000000, 100000000, 32000000},
    {160000000, 160000000, 53000000, 100000000, 32000000},
    {192000000, 192000000, 64000000, 100000000, 32000000},
};

uint32_t pll_rate, source_rate;
uint8_t source_divider, flash_divider, peripheral_divider;
uint16_t system_divider;
uint8_t pll_source, pll_divider, clock_profile;
bool scale_voltage;

void clock_enable_scaling(void)
{
    scale_voltage = true;
}

void clock_select_profile(unsigned hz)
{
    unsigned profile = CLOCK_PROFILES - 1;
    if (scale_voltage) {
        for (unsigned i = 0; i < CLOCK_PROFILES; ++i)
            if (clock_limits[i].system >= hz) {
                profile = i;
                break;
            }
    }
    clock_profile = profile;
}

unsigned clock_target(unsigned hz)
{
    if (!hz)
        return 0;
    const ClockLimits *limits = &clock_limits[clock_profile];
    if (hz > limits->source || hz > limits->system)
        return UINT32_MAX;

    /* Seek an integer multiple of the requested rate, keeping the
     * flash bus as fast as the selected operating point allows. */
    unsigned target = limits->flash;
    if (target < hz)
        target = hz;
    if (target > limits->source)
        target = limits->source;
    return target >= hz ? target / hz * hz : hz / target * hz;
}

static const uint32_t pll_outputs[] = {192000000, 137000000, 320000000, 480000000};
static const uint8_t pll_prescalers[] = {1, 2, 4, 8};
static const uint8_t pll_postscalers[] = {1, 3, 5, 7};

void clock_find_pll(unsigned hz)
{
    for (unsigned source = 0; source < 4; source++)
        for (unsigned pre = 0; pre < 4; pre++)
            for (unsigned post = 0; post < 4; post++) {
                if (pll_outputs[source] / pll_prescalers[pre] / pll_postscalers[post] == hz) {
                    pll_source = source;
                    pll_divider = pre * 4 + post;
                    pll_rate = hz;
                    return;
                }
            }
    pll_rate = UINT32_MAX;
}
