#ifndef SI_WAKE_SOURCE_H
#define SI_WAKE_SOURCE_H

#include "driver/wakeup.h"

extern WakePin wake_pins[8];
extern uint8_t charge_attributes, input_attributes;
extern const WakeConfig *active_wake;
/* The pads that may wake the chip, a bit for each. */
extern uint8_t wake_mask;
unsigned collect_sources(void);

#endif
