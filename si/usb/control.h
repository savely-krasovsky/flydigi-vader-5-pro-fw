#ifndef SI_USB_CONTROL_H
#define SI_USB_CONTROL_H

#include "usb/device.h"

enum { USB_APPLY_ADDRESS = 2 };

/* The transfer phase belongs to the interrupting device, even if a
 * setup callback switches the active request workspace. */
void usb_dispatch_setup(UsbDevice *device, uint8_t *phase);
uint8_t *usb_stage(UsbDevice *device, const UsbRequest *request, const void *data, unsigned size);
void usb_control_read(uint8_t *destination, unsigned length);
void usb_control_tx(UsbDevice *device);
unsigned usb_control_status(void);
void usb_control_write(unsigned command);
void usb_ack_status(void);
void usb_ack_data(void);
void usb_stall(void);
void usb_send_status(void);

#endif
