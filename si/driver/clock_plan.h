#ifndef SI_CLOCK_PLAN_H
#define SI_CLOCK_PLAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CLOCK_PROFILES = 4 };

typedef struct {
    uint32_t source, system, peripheral, flash, auxiliary;
} ClockLimits;

_Static_assert(sizeof(ClockLimits) == 20 && offsetof(ClockLimits, flash) == 12,
               "BR23 clock limits");

extern const uint8_t system_voltage[CLOCK_PROFILES];
extern ClockLimits clock_limits[CLOCK_PROFILES];
extern uint32_t pll_rate, source_rate;
extern uint32_t system_rate, peripheral_rate, timer_rate;
extern uint8_t source_divider, flash_divider, peripheral_divider;
extern uint16_t system_divider;
extern uint8_t pll_source, pll_divider, clock_profile;
extern bool scale_voltage;

void clock_enable_scaling(void);
void clock_select_profile(unsigned hz);
unsigned clock_target(unsigned hz);
void clock_find_pll(unsigned hz);
uint8_t system_min_divider(unsigned hz);
void clock_plan(unsigned source, unsigned hz);

enum { CLOCK_MAIN_SELECT = 7u << 6, CLOCK_MAIN_RC = 4u << 6 };

typedef struct {
    void (*stop)(void);
    void (*restart)(void);
} ClockClient;

_Static_assert(sizeof(ClockClient) == 8, "clock change callbacks");

#define CLOCK_CRITICAL_HANDLE_REG(name, enter, exit)                                               \
    const ClockClient clock_##name                                                                 \
        __attribute__((section(".clock_critical_txt"), used)) = {enter, exit}

extern const ClockClient clock_clients[], clock_clients_end[];

static inline bool clock_prepare(unsigned hz)
{
    clock_select_profile(hz);
    pll_rate = clock_target(hz);
    if (pll_rate != UINT32_MAX)
        clock_find_pll(pll_rate);
    if (pll_rate == UINT32_MAX)
        return false;
    clock_plan(pll_rate, hz);
    return true;
}

#endif
