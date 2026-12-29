#ifndef SI_TICK_H
#define SI_TICK_H

#include "kernel/interrupt.h"
#include <stdbool.h>
#include <stdint.h>

enum { SECOND_US = 1000000, TICKS_PER_SECOND = 100, TICK_US = SECOND_US / TICKS_PER_SECOND };

/* The control register of the tick timer. */
enum { TICK_ENABLE = 1u << 0, TICK_CLEAR = 1u << 6 };

void tick_pause(void *context, uint32_t usec);
void tick_resume(void *context, uint32_t usec);

/* From the moment the tick timer stops for a sleep until it runs again. */
bool tick_is_paused(void);

uint32_t uptime_ticks(void);

INTERRUPT void tick_irq(void);
void tick_start(void);
void tick_timer_init(void);
void tick_stop(void);
void tick_restart(void);

#endif
