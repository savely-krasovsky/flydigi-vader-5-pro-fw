#ifndef SI_HOST_H
#define SI_HOST_H

#include "bluetooth/channels.h"
#include <stdint.h>

struct AclReplies;

void host_task(void);
void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply);
void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle, struct AclReplies *replies);
void host_acl(uint8_t *packet, uint16_t length);

/* Provided by switch/: an output report of the host on the HID interrupt
 * channel. The request holds its ID and the first two bytes after it. */
void hid_output(const uint8_t *packet, ClassicRequest request);

/* Provided by control/: the console has taken the pad over the radio while
 * its USB port is still in use. */
void bluetooth_release_usb(void);

/* The public LE address is derived from the Classic one. */
void le_identify(const uint8_t classic[6]);
void le_set_local_key(const uint8_t key[16]);
void host_reset(void);

#endif
