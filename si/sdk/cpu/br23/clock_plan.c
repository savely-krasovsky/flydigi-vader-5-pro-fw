#include "cpu/br23/clock_plan.h"
#include "base/state.h"
#include "driver/cpu/br23/asm/power/p33.h"
#include "driver/cpu/br23/asm/power_interface.h"

const uint8_t system_voltage[CLOCK_PROFILES] = {SYSVDD_VOL_SEL_105V, SYSVDD_VOL_SEL_108V,
                                                SYSVDD_VOL_SEL_114V, SYSVDD_VOL_SEL_120V};

#pragma data_seg(".clock_data")
ClockLimits clock_limits[CLOCK_PROFILES] = {
    {96000000, 96000000, 32000000, 100000000, 32000000},
    {120000000, 120000000, 40000000, 100000000, 32000000},
    {160000000, 160000000, 53000000, 100000000, 32000000},
    {192000000, 192000000, 64000000, 100000000, 32000000},
};

/* Rates in Hz. */
#pragma bss_seg(".clock_bss")
_Alignas(uint32_t) uint8_t clock_profile;
MODULE_STATE uint32_t source_rate;
uint32_t system_rate, peripheral_rate, timer_rate;

void clock_select_profile(unsigned hz)
{
    if (!scale_voltage) {
        clock_profile = CLOCK_PROFILES - 1;
        return;
    }
    int profile;
    for (profile = 0; profile < CLOCK_PROFILES; ++profile) {
        if (clock_limits[profile].system >= hz)
            break;
    }
    clock_profile = profile == CLOCK_PROFILES ? CLOCK_PROFILES - 1 : profile;
}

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

/* In the order of the selector of JL_CLOCK->CLK_CON2. */
static const uint32_t pll_outputs[] = {192000000, 137000000, 320000000, 480000000};

enum { PLL_OUTPUTS = sizeof pll_outputs / sizeof *pll_outputs };

void clock_find_pll(unsigned hz)
{
    static const uint8_t prescalers[] = {1, 2, 4, 8}, postscalers[] = {1, 3, 5, 7};
    for (unsigned source = 0; source < PLL_OUTPUTS; source++) {
        const uint32_t output = pll_outputs[source];
        for (unsigned pre = 0; pre < sizeof prescalers; pre++) {
            const uint8_t prescale = prescalers[pre];
            for (unsigned post = 0; post < sizeof postscalers; post++) {
                const uint8_t postscale = postscalers[post];
                if (output / prescale / postscale == hz) {
                    pll_source = source;
                    pll_divider = pre * sizeof postscalers + post;
                    pll_rate = hz;
                    return;
                }
            }
        }
    }
    pll_rate = UINT32_MAX;
}

/* Each register holds the divisor minus one. Two of them have three bits. */
enum { MAX_SMALL_DIVIDER = 7 };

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
        p33_soft_reset();
    const ClockLimits *limits = &clock_limits[clock_profile];
    source_divider = clock_divider(source, limits->source, MAX_SMALL_DIVIDER);
    source_rate = source / (source_divider + 1);
    flash_divider = clock_divider(source_rate, limits->flash, UINT8_MAX);
    /* NOLINTNEXTLINE(clang-analyzer-core.DivideZero): the reset ends this */
    uint8_t divide = source_rate / hz;
    if (divide)
        divide = (uint8_t)(divide - 1);
    uint8_t minimum = system_min_divider(source_rate);
    system_divider = divide > minimum ? divide : minimum;
    unsigned system = source_rate / (system_divider + 1);
    system_rate = system;
    peripheral_divider = clock_divider(system, limits->peripheral, MAX_SMALL_DIVIDER);
    peripheral_rate = system / (peripheral_divider + 1);
}
