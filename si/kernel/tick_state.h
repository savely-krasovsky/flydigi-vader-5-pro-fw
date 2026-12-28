#ifndef SI_TICK_STATE_H
#define SI_TICK_STATE_H

#include <stdint.h>

/* The scheduler counts from zero. Public clocks in runtime start at ten. */
extern volatile uint32_t os_ticks;

#endif
