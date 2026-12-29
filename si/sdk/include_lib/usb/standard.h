#ifndef SI_STANDARD_H
#define SI_STANDARD_H

#include "usb/device.h"

/* The gamepad can handle a SETUP before the generic EP0 dispatcher. */
unsigned usb_standard(UsbDevice *device, UsbRequest *request);

#endif
