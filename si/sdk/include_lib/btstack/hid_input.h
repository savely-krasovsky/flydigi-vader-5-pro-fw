#ifndef SI_HID_INPUT_H
#define SI_HID_INPUT_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t type, handle, flags, acl_size[2], length[2], channel[2], transaction;
} HidInputHeader;

_Static_assert(sizeof(HidInputHeader) == 10 && offsetof(HidInputHeader, channel) == 7,
               "H4 HID input header");

/* The same as hid_write_header. */
void hid_input_header(unsigned payload, HidInputHeader *header);
/* Send the framed packet and count it against the outstanding ACL packets. */
void hid_send_report(const HidInputHeader *header);
/* Answer a request on the control channel. */
void hid_handshake(uint8_t result);

#endif
