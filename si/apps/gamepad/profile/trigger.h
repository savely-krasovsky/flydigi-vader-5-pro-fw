#ifndef SI_TRIGGER_H
#define SI_TRIGGER_H

#include "apps/gamepad/profile/mapping.h"

#include <stdint.h>

void track_trigger(Mapper *mapper, Mapping *mapping, uint8_t index, unsigned invert, uint8_t axis);

#endif
