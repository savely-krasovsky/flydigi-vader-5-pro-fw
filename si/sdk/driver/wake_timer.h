#ifndef SI_WAKE_TIMER_H
#define SI_WAKE_TIMER_H

#include "base/list.h"
#include <stdint.h>

void power_suspend(ListHead *head, uint32_t usec);
void __low_power_resume(uint32_t usec);
void __low_power_sys_resume(uint32_t usec);

void sleep_timer_start(void);
void sleep_timer_rearm(void);
uint32_t __tcnt_us(uint32_t usec);

#endif
