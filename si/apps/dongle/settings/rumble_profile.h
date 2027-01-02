#ifndef SI_GAMEPAD_RUMBLE_PROFILE_H
#define SI_GAMEPAD_RUMBLE_PROFILE_H

#include <stdint.h>

/* The gamepad keeps the selected level. The serial interface, a gesture and
 * the stored settings change it. */
enum { RUMBLE_LOW = 96, RUMBLE_MEDIUM = 144, RUMBLE_DEFAULT = 184, RUMBLE_HIGH = 224 };

uint8_t rumble_profile(void);
void rumble_set_profile(uint8_t profile);

#endif
