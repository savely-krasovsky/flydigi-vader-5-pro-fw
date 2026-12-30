#ifndef SI_RECEIVE_H
#define SI_RECEIVE_H

#include "usb/device.h"
#include "usb/endpoint.h"
#include <stdbool.h>
#include <stdint.h>

void hid_receive(UsbDevice *device, unsigned endpoint);

/* The output reports of the host wait in two banks that the USB interrupt
 * fills in turn. The first one goes out first. */
bool hid_report_pending(void);
bool hid_take_report(uint8_t report[USB_PACKET_SIZE]);

#endif
