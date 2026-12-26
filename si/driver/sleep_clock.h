#ifndef SI_SLEEP_CLOCK_H
#define SI_SLEEP_CLOCK_H

#include "system/interrupt.h"
#include <stdbool.h>
#include <stdint.h>

void sleep_clock_set(uint32_t hz);
void rc_calibrate(void);
void rc_timer_enable(bool enable);
INTERRUPT void rc_timer_irq(void);

#endif
