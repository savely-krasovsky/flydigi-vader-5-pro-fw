#ifndef SI_USB_BUS_H
#define SI_USB_BUS_H

#include "usb/device.h"
#include <stdbool.h>

enum { USB_MASS_STORAGE = 1, USB_HID = 8 };

void usb_bus_reset(UsbDevice *device);
void usb_resume(void);

/* Notify the application of one INTRUSB_* bit. On reset and resume a true
 * result requests a restart of the chip. */
bool usb_bus_event(unsigned event);

#endif
