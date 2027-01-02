#ifndef SI_USB_HID_H
#define SI_USB_HID_H

#include "usb/device.h"
#include <stdbool.h>

void hid_open_endpoints(void);
void hid_expect_report(UsbDevice *device);

/* The application selects the interfaces and handles SET_REPORT data. */
bool hid_has_auxiliary_interface(void);
unsigned hid_set_report(UsbDevice *device, UsbRequest *request);

#endif
