#include "driver/clock_plan.h"
#include "reconstruction/catalog.h"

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
    /* The two directions of the divider share one predicated block.
     * Clamping selects the first, even for a stopped clock, where the
     * PI32v2 divider returns zero. C division would be undefined. */
    __asm__("if (%0 >= %1) {\n"
            "    %0 = %0 / %1 (u)\n"
            "} else {\n"
            "    %0 = %1 / %0 (u)\n"
            "}"
            : "+r"(target)
            : "r"(hz));
    return target * hz;
}

const uint32_t pll_outputs[] = {192000000, 137000000, 320000000, 480000000};

_Static_assert(offsetof(FirmwareCatalog, pll_outputs) == 0x510 &&
                   sizeof catalog.pll_outputs == sizeof pll_outputs,
               "PLL outputs");

void clock_find_pll(unsigned hz)
{
    for (unsigned source = 0; source < 4; source++) {
        const uint32_t output = catalog.pll_outputs[source];
        for (unsigned pre = 0; pre < 4; pre++) {
            const uint8_t prescale = catalog.literals.pll_prescalers[pre];
            for (unsigned post = 0; post < 4; post++) {
                const uint8_t postscale = catalog.literals.pll_postscalers[post];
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
