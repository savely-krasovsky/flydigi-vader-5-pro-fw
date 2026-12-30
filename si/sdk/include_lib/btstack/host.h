#ifndef SI_HOST_H
#define SI_HOST_H

#include "btstack/channels.h"
#include <stdint.h>

void host_task(void);

/* SI sends over the H4 transport registered by the controller. */
unsigned bluetooth_disconnect(void);
/* The packet begins with the handle, without its H4 type. */
void hci_send_acl(const uint8_t *data, uint16_t size);

/* The profile handles connection responses, HID readiness and teardown. */
void classic_channel_response(uint8_t result);
void classic_hid_ready(void);
void classic_control_closed(void);

/* The two HID channels. An interrupt request carries the report ID and
 * the first two bytes after it. */
void hid_control_request(uint8_t transaction, uint8_t report);
void hid_output(const uint8_t *packet, ClassicRequest request);

/* Copy the advertised name before asking the profile for its LE address. */
void le_identify(const uint8_t classic[6]);
void le_set_local_key(const uint8_t key[16]);
void host_reset(void);

#endif
