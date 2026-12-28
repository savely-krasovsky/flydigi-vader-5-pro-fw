#ifndef SI_USB_HID_H
#define SI_USB_HID_H

#include "usb/device.h"
#include "usb/endpoint.h"

extern uint8_t hid_rx[USB_DMA_STRIDE];
extern uint8_t usb_aux_tx[USB_PACKET_SIZE + 2];

enum { HANDSHAKE_ADDRESS = 1, HANDSHAKE_CONFIRM = 2, HANDSHAKE_BAUD = 3, HANDSHAKE_TIMEOUT = 5 };

enum { HID_FIRST_READY = 1, HID_SECOND_READY = 2 };
enum { USB_ADDRESS_SET = 1u << 0 };
unsigned hid_descriptor_length(unsigned interface);
const uint8_t *hid_descriptor(unsigned interface);
void hid_expect_report(UsbDevice *device);
unsigned hid_set_report(UsbDevice *device, UsbRequest *request);
void hid_receive(UsbDevice *device, unsigned endpoint);

/* The options record that a pairing over USB marks as changed. */
void features_load(void);

/* The output reports of the host wait in two banks that the USB interrupt
 * fills in turn. The first one goes out first. */
bool hid_report_pending(void);
bool hid_take_report(uint8_t report[USB_PACKET_SIZE]);

#endif
