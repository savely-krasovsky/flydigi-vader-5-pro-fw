#ifndef SI_USB_CONTROL_H
#define SI_USB_CONTROL_H

#include "usb/device.h"

enum { USB_APPLY_ADDRESS = 2 };

uint8_t *usb_stage(UsbDevice *device, unsigned requested, const void *data, unsigned size);
void usb_control_tx(UsbDevice *device);

#endif
