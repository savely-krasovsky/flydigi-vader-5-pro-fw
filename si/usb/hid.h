#ifndef SI_USB_HID_H
#define SI_USB_HID_H

#include "usb/device.h"
#include "usb/endpoint.h"

extern uint8_t hid_rx[USB_DMA_STRIDE];

unsigned hid_receive(UsbDevice *device, unsigned endpoint);
void hid_send_address(void);
void hid_process(void);

#endif
