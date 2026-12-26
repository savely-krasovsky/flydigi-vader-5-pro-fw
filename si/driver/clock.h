#ifndef SI_CLOCK_H
#define SI_CLOCK_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t system, peripheral, timer;
} ClockRates;

_Static_assert(sizeof(ClockRates) == 12 && offsetof(ClockRates, peripheral) == 4, "clock tree");

extern volatile ClockRates rates;
unsigned clock_rate(const char *name);
void clock_start(void);
void clock_read_status(void);
void clock_set(const char *name, unsigned hz);

#endif
