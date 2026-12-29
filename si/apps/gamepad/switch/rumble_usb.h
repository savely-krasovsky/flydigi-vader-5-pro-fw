#ifndef SI_RUMBLE_USB_H
#define SI_RUMBLE_USB_H

#include "apps/gamepad/switch/rumble.h"
#include <stdbool.h>

bool switch_rumble_usb(uint8_t *history, RumbleBand *band);

#endif
