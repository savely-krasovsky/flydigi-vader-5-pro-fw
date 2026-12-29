#ifndef SI_DISPLAY_H
#define SI_DISPLAY_H

#include "apps/gamepad/link/wire.h"
#include "apps/gamepad/lighting/patterns.h"

void display_loop(AnimationBank bank);
void display_receive(const DisplayState *state);

#endif
