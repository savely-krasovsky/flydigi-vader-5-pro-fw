#include "driver/clock_plan.h"

const uint8_t system_voltage[CLOCK_PROFILES] = {7, 8, 10, 12};

#pragma data_seg(".clock_data")
ClockLimits clock_limits[CLOCK_PROFILES] = {
    {96000000, 96000000, 32000000, 100000000, 32000000},
    {120000000, 120000000, 40000000, 100000000, 32000000},
    {160000000, 160000000, 53000000, 100000000, 32000000},
    {192000000, 192000000, 64000000, 100000000, 32000000},
};

/* The early clock setup publishes the selected profile and rates in Hz. */
#pragma bss_seg(".clock_bss")
uint8_t clock_profile;
uint32_t source_rate, system_rate, peripheral_rate, timer_rate;

unsigned clock_target(unsigned hz)
{
    const ClockLimits limits = clock_limits[clock_profile];
    if (hz > limits.source || hz > limits.system)
        return UINT32_MAX;

    /* Seek an integer multiple of the requested rate, keeping the
     * flash bus as fast as the selected operating point allows. */
    unsigned target = limits.flash;
    if (target < hz)
        target = hz;
    if (target > limits.source)
        target = limits.source;
    if (hz == 0)
        return 0;
    return (target >= hz ? target / hz : hz / target) * hz;
}

static const uint32_t pll_outputs[] = {192000000, 137000000, 320000000, 480000000};

void clock_find_pll(unsigned hz)
{
    static const uint8_t prescalers[] = {1, 2, 4, 8}, postscalers[] = {1, 3, 5, 7};
    for (unsigned source = 0; source < 4; source++) {
        const uint32_t output = pll_outputs[source];
        for (unsigned pre = 0; pre < 4; pre++) {
            const uint8_t prescale = prescalers[pre];
            for (unsigned post = 0; post < 4; post++) {
                const uint8_t postscale = postscalers[post];
                if (output / prescale / postscale == hz) {
                    pll_source = source;
                    pll_divider = pre * 4 + post;
                    pll_rate = hz;
                    return;
                }
            }
        }
    }
    pll_rate = UINT32_MAX;
}
