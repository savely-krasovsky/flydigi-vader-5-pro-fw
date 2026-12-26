#ifndef SI_STANDBY_H
#define SI_STANDBY_H

#include <stdbool.h>
#include <stdint.h>

void standby_delay(unsigned usec);
void standby_voltage(uint8_t level);
void standby_override(bool enable);
void standby_enter(void);

#endif
