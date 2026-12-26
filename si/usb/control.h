#ifndef SI_USB_CONTROL_H
#define SI_USB_CONTROL_H

#include "usb/device.h"

void usb_control_irq(UsbWorkspace *usb);
uint8_t *usb_stage(UsbDevice *device, unsigned requested, const void *data, unsigned size);
void usb_control_read(uint8_t *destination, unsigned length);
void usb_control_tx(UsbDevice *device);
unsigned usb_control_status(void);
void usb_control_write(unsigned command);
void usb_ack_status(void);
void usb_ack_data(void);
void usb_stall(void);
void usb_send_status(void);

#endif
