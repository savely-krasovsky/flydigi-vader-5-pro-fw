#ifndef SI_USB_HID_SETUP_H
#define SI_USB_HID_SETUP_H

#include "usb/device.h"

/* The setup requests of the gamepad interface and of the second interface of
 * the composite mode. */
unsigned hid_setup(UsbDevice *device, UsbRequest *request);
unsigned hid_aux_setup(UsbDevice *device, UsbRequest *request);

#endif
