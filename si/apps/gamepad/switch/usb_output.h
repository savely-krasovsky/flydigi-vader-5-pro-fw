#ifndef SI_SWITCH_USB_OUTPUT_H
#define SI_SWITCH_USB_OUTPUT_H

#include "apps/gamepad/switch/session.h"
#include <stdint.h>

/* Take a report of the host on the cable. */
void switch_usb_report(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                       const uint8_t *report);

#endif
