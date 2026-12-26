#ifndef SI_CLOCK_LOOKUP_H
#define SI_CLOCK_LOOKUP_H

#include "driver/clock_plan.h"
#include "reconstruction/catalog.h"
#include <string.h>

/* The BR23 ROM comparison only reads its arguments. The SDK clock
 * module declares strcmp readonly even in constant-name clock queries. */
extern int strcmp(const char *, const char *) __attribute__((pure));

/* BR23 cpu.a clock.c.o marks clk_get as always-inline-when-const-args.
 * A constant clock name still runs the ROM string comparisons. */
static inline __attribute__((always_inline_when_const_args)) int clock_lookup(const char *name)
{
    enum { NO_CLOCK = -22 };
    if (!strcmp(name, catalog.literals.system_clock))
        return system_rate;
    if (!strcmp(name, catalog.literals.lsb_clock_name))
        return peripheral_rate;
    if (!strcmp(name, catalog.literals.pin_reply.uart))
        return timer_rate;
    if (!strcmp(name, catalog.literals.timer_clock_name))
        return timer_rate;
    if (!strcmp(name, catalog.literals.sd_clock_name))
        return peripheral_rate;
    if (!strcmp(name, catalog.literals.spi_clock_name))
        return peripheral_rate;
    if (!strcmp(name, catalog.literals.adc_clock_name))
        return peripheral_rate;
    if (!strcmp(name, catalog.literals.mcpwm_clock_name))
        return peripheral_rate;
    if (!strcmp(name, catalog.literals.pin_reply.plnk))
        return peripheral_rate;
    return NO_CLOCK;
}

#endif
