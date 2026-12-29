#ifndef SI_GAMEPAD_USB_DEVICE_H
#define SI_GAMEPAD_USB_DEVICE_H

#include "system/event.h"

void usb_events_reset(void);
void usb_device_dispatch(SystemEvent *event, void *context);

/* The gamepad disconnects Bluetooth before resetting the USB mode. */
void usb_release_radio(void);

#endif
