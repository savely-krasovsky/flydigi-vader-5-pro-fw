#ifndef SI_WAKE_TIMER_H
#define SI_WAKE_TIMER_H

#include <stdint.h>

void power_resume_clients(uint32_t usec);
void power_resume(uint32_t usec);

void sleep_timer_start(void);
void sleep_timer_rearm(void);
uint32_t sleep_timer_elapsed(uint8_t select);
uint32_t sleep_timer_cycles(uint32_t usec);

#endif
