#ifndef SI_USB_REQUEST_H
#define SI_USB_REQUEST_H

#include "usb/device.h"
#include <stdint.h>

/* The transfer phase belongs to the interrupting device, even if a
 * setup callback switches the active request workspace. */
void usb_dispatch_setup(UsbDevice *device, uint8_t *phase);

#endif
