#ifndef SI_GAMEPAD_USB_HID_H
#define SI_GAMEPAD_USB_HID_H

#include "usb/endpoint.h"
#include <stdint.h>

enum { HANDSHAKE_ADDRESS = 1, HANDSHAKE_CONFIRM = 2, HANDSHAKE_BAUD = 3, HANDSHAKE_TIMEOUT = 5 };

/* CableState.phase: how far the handshake with a console has come. */
enum { CABLE_CONFIGURED = 0, CABLE_ADDRESS_SENT = 2, CABLE_CONFIRMED = 3 };

/* The first bytes of a peer address that a vendor tool has set. */
enum { VENDOR_ADDRESS_FIRST = 0x55, VENDOR_ADDRESS_SECOND = 0xaa };

/* A bit of link_flags(). */
enum { USB_ADDRESS_SET = 1u << 0 };

unsigned hid_configure(unsigned port, uint8_t *output, unsigned *interface);
void usb_send_report(const uint8_t *buffer, uint8_t length);

/* The report map served for each interface. */
unsigned hid_descriptor_length(unsigned interface);
const uint8_t *hid_descriptor(unsigned interface);

/* The options record that a pairing over USB marks as changed. */
void features_load(void);

#endif
