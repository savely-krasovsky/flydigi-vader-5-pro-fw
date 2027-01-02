#ifndef SI_GAMEPAD_USB_DEVICE_H
#define SI_GAMEPAD_USB_DEVICE_H

void usbstack_init(void);

/* The gamepad disconnects Bluetooth before resetting the USB mode. */
void usb_release_radio(void);

#endif
