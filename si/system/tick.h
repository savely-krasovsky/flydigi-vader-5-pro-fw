#ifndef SI_TICK_H
#define SI_TICK_H

#include <stdint.h>

enum { TICKS_PER_SECOND = 100 };

extern volatile uint32_t jiffies;
extern volatile uint32_t os_ticks;

void tick_start(void);
void tick_stop(void);
void tick_restart(void);

#endif
