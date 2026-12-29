#ifndef SI_PROFILE_COMMAND_H
#define SI_PROFILE_COMMAND_H

#include "include_lib/btstack/flashplay.h"
#include "apps/gamepad/profile/report.h"
#include "apps/gamepad/profile/mapping.h"
#include <stdint.h>

/* A command of the phone, as flashplay_command gets it. */
void flashplay_receive(Mapper *mapper, Mapping *mapping, FlashplayState *flashplay,
                       const uint8_t *value, unsigned length,
                       uint8_t serial[FLASHPLAY_SERIAL_SIZE]);

#endif
