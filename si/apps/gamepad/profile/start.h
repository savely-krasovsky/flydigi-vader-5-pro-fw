#ifndef SI_START_H
#define SI_START_H

#include "apps/gamepad/profile/mapping.h"

#include <stdint.h>

void track_start_button(Mapper *mapper, Mapping *mapping, uint8_t binding, uint8_t delay);
uint8_t track_start_motion(Mapper *mapper, Mapping *mapping, uint8_t binding, uint8_t delay);
void track_start_axis(Mapper *mapper, Mapping *mapping, uint8_t source);

#endif
