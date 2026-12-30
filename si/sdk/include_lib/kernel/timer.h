#ifndef SI_TIMER_H
#define SI_TIMER_H

#include <stdint.h>

enum { HIGH_TICK_MS = 2, TICK_MS = 10 };

typedef void (*TimerCallback)(void *argument);

/* SI can reuse an ID in both Timer1 queues. usr_timer_del cancels priority 1,
 * timer_user_cancel cancels priority 0. */
void timer_user_cancel(uint16_t id);

uint32_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once);
uint8_t timer_high_idle(void);

#endif
