#ifndef SI_DESCRIPTOR_H
#define SI_DESCRIPTOR_H

#include "usb/device.h"
#include <stdint.h>

/* The gamepad supplies the device identity and the power budget of each mode. */
enum { USB_CONFIG_HEADER_SIZE = 9 };
const uint8_t *usb_configuration_header(void);
void usb_descriptor(UsbDevice *device, uint8_t *phase, const UsbRequest *request);

#endif
