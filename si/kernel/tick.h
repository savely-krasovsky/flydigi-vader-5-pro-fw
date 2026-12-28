#ifndef SI_TICK_H
#define SI_TICK_H

#include "kernel/interrupt.h"
#include <stdint.h>

enum { TICKS_PER_SECOND = 100, TICK_ENABLE = 1u, TICK_CLEAR = 1u << 6 };

extern volatile uint32_t os_ticks;
extern volatile uint32_t sleep_cycles;
extern volatile uint8_t tick_paused;

void tick_pause(void *context, uint32_t usec);
void tick_resume(void *context, uint32_t usec);

uint32_t uptime_ticks(void);

INTERRUPT void tick_irq(void);
void tick_timer_init(void);
void tick_stop(void);
void tick_restart(void);

#endif
