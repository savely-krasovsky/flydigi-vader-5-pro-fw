#ifndef SI_START_H
#define SI_START_H

#include "profile/mapping.h"

#include <stdint.h>

void track_start_button(Mapper *mapper, const Mapping *mapping, uint8_t binding, uint8_t delay);
uint8_t track_start_motion(Mapper *mapper, const Mapping *mapping, uint8_t binding, uint8_t delay);
void track_start_axis(Mapper *mapper, const Mapping *mapping, uint8_t source);

#endif
