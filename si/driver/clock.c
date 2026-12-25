#include "driver/clock.h"
#include <string.h>

/* The early clock setup publishes the rates in Hz. */
static volatile ClockRates rates;

unsigned clock_rate(const char *name)
{
    enum { NO_CLOCK = -22 };
    if (!strcmp(name, "sys"))
        return rates.system;
    if (!strcmp(name, "lsb"))
        return rates.peripheral;
    if (!strcmp(name, "uart") || !strcmp(name, "timer"))
        return rates.timer;
    if (!strcmp(name, "sd") || !strcmp(name, "spi") || !strcmp(name, "adc") ||
        !strcmp(name, "mcpwm") || !strcmp(name, "plnk"))
        return rates.peripheral;
    return NO_CLOCK;
}
