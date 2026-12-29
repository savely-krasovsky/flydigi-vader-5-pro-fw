#ifndef SI_BLUETOOTH_FLASHPLAY_H
#define SI_BLUETOOTH_FLASHPLAY_H

#include <stdint.h>

enum { FLASHPLAY_SERIAL_SIZE = 16 };

/* Provided by apps/gamepad/profile/: a command that the phone wrote to the attribute of
 * Flashplay. The product reply is built in the workspace of the caller. */
void flashplay_command(const uint8_t *value, unsigned length,
                       uint8_t serial[FLASHPLAY_SERIAL_SIZE]);

#endif
