#ifndef SI_CLOCK_LOOKUP_H
#define SI_CLOCK_LOOKUP_H

#include "driver/clock_plan.h"
#include <string.h>

static inline int clock_lookup(const char *name)
{
    enum { NO_CLOCK = -22 };
    if (!strcmp(name, "sys"))
        return system_rate;
    if (!strcmp(name, "lsb"))
        return peripheral_rate;
    if (!strcmp(name, "uart"))
        return timer_rate;
    if (!strcmp(name, "timer"))
        return timer_rate;
    if (!strcmp(name, "sd"))
        return peripheral_rate;
    if (!strcmp(name, "spi"))
        return peripheral_rate;
    if (!strcmp(name, "adc"))
        return peripheral_rate;
    if (!strcmp(name, "mcpwm"))
        return peripheral_rate;
    if (!strcmp(name, "plnk"))
        return peripheral_rate;
    return NO_CLOCK;
}

#endif
