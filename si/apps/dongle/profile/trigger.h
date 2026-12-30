#ifndef SI_TRIGGER_H
#define SI_TRIGGER_H

#include "profile/mapping.h"

#include <stdint.h>

void track_trigger(Mapper *mapper, const Mapping *mapping, uint8_t index, unsigned invert,
                   uint8_t axis);

#endif
