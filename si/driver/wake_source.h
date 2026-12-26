#ifndef SI_WAKE_SOURCE_H
#define SI_WAKE_SOURCE_H

#include "driver/wakeup.h"

extern WakePin wake_pins[8];
extern uint8_t charge_attributes, input_attributes;
unsigned collect_sources(void);

#endif
