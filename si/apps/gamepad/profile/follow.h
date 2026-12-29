#ifndef SI_FOLLOW_H
#define SI_FOLLOW_H

#include "apps/gamepad/profile/mapping.h"

#include <stdint.h>

void track_follow(Mapper *mapper, Mapping *mapping, uint8_t index, unsigned axis);
void track_ease(Mapper *mapper, uint8_t index, unsigned axis);

#endif
