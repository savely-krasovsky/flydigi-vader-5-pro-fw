#ifndef SI_SWITCH_REQUEST_H
#define SI_SWITCH_REQUEST_H

#include "apps/gamepad/switch/session.h"

/* Bits of report_flags(). */
enum {
    MCU_RESUME = 1u << 0,
    STANDARD_REQUEST = 1u << 1,
    MCU_READY = 1u << 2,
    EXTENDED_REQUEST = 1u << 3,
    MCU_PENDING = 1u << 7
};

/* Take what the console has asked since the last tick: a change of the
 * reports, and a request to the MCU. */
void switch_serve_requests(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level);

#endif
