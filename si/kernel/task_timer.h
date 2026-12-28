#ifndef SI_TASK_TIMER_H
#define SI_TASK_TIMER_H

#include "kernel/timer.h"
#include <stdint.h>

void timer_task(void);
uint16_t timer_add(void *argument, TimerCallback callback, uint32_t ms);
uint16_t timer_once(void *argument, TimerCallback callback, uint32_t ms);
void timer_modify(uint16_t id, uint32_t ms);
void timer_restart(uint16_t id);
void timer_cancel(uint16_t id);
void timer_cancel_once(uint16_t id);
void timer_set_argument(uint16_t id, void *argument);

uint32_t timer_high_once(void *argument, TimerCallback callback, uint32_t ms);
void timer_user_cancel(uint16_t id);

void timer_cancel_pending(uint16_t id);

#endif
