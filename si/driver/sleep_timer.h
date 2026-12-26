#ifndef SI_SLEEP_TIMER_H
#define SI_SLEEP_TIMER_H

#include <stdbool.h>
#include <stdint.h>

enum { TIMER_CLIENTS = 2, TIMER_SYSTEM = 4 };

void sleep_timer_start(void);
void sleep_timer_rearm(void);
bool sleep_timer_active(unsigned index);
uint32_t sleep_timer_remaining(void);
bool sleep_timer_set(uint8_t address, uint32_t usec);
uint32_t sleep_timer_usec(uint32_t cycles);
uint32_t sleep_timer_period(uint8_t address);
uint32_t sleep_timer_elapsed(uint8_t select);
uint64_t sleep_timer_cycles(uint32_t usec);

#endif
