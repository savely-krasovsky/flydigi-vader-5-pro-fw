#ifndef SI_USB_HID_H
#define SI_USB_HID_H

#include "usb/device.h"
#include "usb/endpoint.h"
#include <stdint.h>

enum { HANDSHAKE_ADDRESS = 1, HANDSHAKE_CONFIRM = 2, HANDSHAKE_BAUD = 3, HANDSHAKE_TIMEOUT = 5 };

/* CableState.phase: how far the handshake with a console has come. */
enum { CABLE_CONFIGURED = 0, CABLE_ADDRESS_SENT = 2, CABLE_CONFIRMED = 3 };

/* The first bytes of a peer address that a vendor tool has set. */
enum { VENDOR_ADDRESS_FIRST = 0x55, VENDOR_ADDRESS_SECOND = 0xaa };

enum { HID_FIRST_READY = 1, HID_SECOND_READY = 2 };
/* A bit of link_flags(). */
enum { USB_ADDRESS_SET = 1u << 0 };

unsigned hid_configure(unsigned port, uint8_t *output, unsigned *interface);
void hid_reset(UsbDevice *device, unsigned interface);
void hid_open_endpoints(void);
void hid_expect_report(UsbDevice *device);

/* Gamepad-specific report descriptors and SET_REPORT processing. */
unsigned hid_descriptor_length(unsigned interface);
const uint8_t *hid_descriptor(unsigned interface);
unsigned hid_set_report(UsbDevice *device, UsbRequest *request);

/* The options record that a pairing over USB marks as changed. */
void features_load(void);

#endif
