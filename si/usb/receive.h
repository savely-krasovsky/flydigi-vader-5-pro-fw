#ifndef SI_RECEIVE_H
#define SI_RECEIVE_H

#include "usb/device.h"
#include "usb/endpoint.h"
#include <stdbool.h>
#include <stdint.h>

unsigned usb_read_packet(unsigned endpoint, uint8_t *buffer, unsigned length, UsbReadMode mode);
/* Read whole 64-byte packets from a double-buffered OUT endpoint. */
unsigned usb_read_blocks(unsigned endpoint, uint8_t *data, unsigned length);

void hid_receive(UsbDevice *device, unsigned endpoint);

/* The output reports of the host wait in two banks that the USB interrupt
 * fills in turn. The first one goes out first. */
bool hid_report_pending(void);
bool hid_take_report(uint8_t report[USB_PACKET_SIZE]);

#endif
