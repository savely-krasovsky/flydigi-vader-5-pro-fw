#ifndef SI_DRIVER_WAKEUP_STATE_H
#define SI_DRIVER_WAKEUP_STATE_H

#include "driver/wakeup.h"

enum { WAKE_CHANNELS = 8 };

extern WakePin wake_pins[WAKE_CHANNELS];
extern uint8_t charge_attributes, input_attributes;
extern const WakeConfig *active_wake;
/* The channels that may wake the chip, a bit for each. */
extern uint8_t wake_mask;

#endif
