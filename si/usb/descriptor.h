#ifndef SI_DESCRIPTOR_H
#define SI_DESCRIPTOR_H

#include "usb/device.h"
#include <stdint.h>

void usb_descriptor(UsbDevice *device, uint8_t *phase, const UsbRequest *request);

#endif
