#ifndef SI_TICK_H
#define SI_TICK_H

#include <stdint.h>

enum { TICKS_PER_SECOND = 100 };

extern volatile uint32_t jiffies;
extern volatile uint32_t os_ticks;
extern volatile uint32_t sleep_cycles;
extern volatile uint8_t tick_paused;

void tick_pause(void *context, uint32_t usec);
void tick_resume(void *context, uint32_t usec);

void tick_start(void);
void tick_stop(void);
void tick_restart(void);

#endif
