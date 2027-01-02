#include "driver/cpu/br23/asm/clock.h"
#include "cpu/br23/clock_plan.h"
#include <string.h>

int clk_get(const char *name)
{
    enum { NO_CLOCK = -22 };
    if (!strcmp(name, "sys"))
        return (int)system_rate;
    if (!strcmp(name, "lsb"))
        return (int)peripheral_rate;
    if (!strcmp(name, "uart"))
        return (int)timer_rate;
    if (!strcmp(name, "timer"))
        return (int)timer_rate;
    if (!strcmp(name, "sd"))
        return (int)peripheral_rate;
    if (!strcmp(name, "spi"))
        return (int)peripheral_rate;
    if (!strcmp(name, "adc"))
        return (int)peripheral_rate;
    if (!strcmp(name, "mcpwm"))
        return (int)peripheral_rate;
    if (!strcmp(name, "plnk"))
        return (int)peripheral_rate;
    return NO_CLOCK;
}
