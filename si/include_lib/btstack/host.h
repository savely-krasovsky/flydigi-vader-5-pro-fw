#ifndef SI_HOST_H
#define SI_HOST_H

#include "include_lib/btstack/channels.h"
#include <stdint.h>

void host_task(void);

/* Provided by apps/gamepad/switch/: an output report of the host on the HID interrupt
 * channel. The request holds its ID and the first two bytes after it. */
void hid_output(const uint8_t *packet, ClassicRequest request);

/* Provided by apps/gamepad/: the console has taken the pad over the radio while
 * its USB port is still in use. */
void bluetooth_release_usb(void);

/* Derive the public LE address from the Classic one and set the name. */
void le_identify(const uint8_t classic[6]);
void le_set_local_key(const uint8_t key[16]);
void host_reset(void);

#endif
