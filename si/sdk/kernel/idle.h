#ifndef SI_IDLE_H
#define SI_IDLE_H

#include <stdint.h>

typedef enum { SLEEP_ABORT, SLEEP_TIMED, SLEEP_INDEFINITE } SleepState;

void vApplicationIdleHook(void);
uint32_t idle_ticks(void);
SleepState idle_state(void);
uint32_t idle_sleep_ticks(void);
void idle_advance(uint32_t ticks);
void scheduler_start(void);

#endif
