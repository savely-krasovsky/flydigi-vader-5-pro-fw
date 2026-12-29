#ifndef SI_HID_PACKET_H
#define SI_HID_PACKET_H

#include "include_lib/btstack/hid_input.h"

enum { HID_INPUT = 0xa1 };

/* Write the headers for a report of payload bytes on the interrupt channel. */
void hid_write_header(unsigned payload, HidInputHeader *header);

#endif
