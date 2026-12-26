#ifndef SI_TIMER_H
#define SI_TIMER_H

#include <stdint.h>

enum { HIGH_TICK_MS = 2, TICK_MS = 10 };

typedef void (*TimerCallback)(void *argument);

/* The high timer service returns the ID in a word. The polling adapter
 * explicitly narrows it for callers with a 16-bit timer ID. */
uint32_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once);
uint32_t timer_high_once(void *argument, TimerCallback callback, uint32_t ms);
uint16_t timer_high_poll(TimerCallback callback);
void timer_high_cancel(uint16_t id);
void timer_user_cancel(uint16_t id);
void timer_user_start(void);
void timer_high_dispatch(void);
uint8_t timer_high_idle(void);

#endif
