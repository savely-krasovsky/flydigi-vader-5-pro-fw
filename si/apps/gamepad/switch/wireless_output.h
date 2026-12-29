#ifndef SI_SWITCH_WIRELESS_OUTPUT_H
#define SI_SWITCH_WIRELESS_OUTPUT_H

#include "include_lib/btstack/host.h"
#include "apps/gamepad/switch/session.h"

/* Take a HID report of the host over Classic, of a console or of an Xbox host. */
void hid_wireless_output(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                         const uint8_t *packet, ClassicRequest request);

#endif
