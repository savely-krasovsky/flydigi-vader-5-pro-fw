#ifndef SI_USB_INTERFACE_H
#define SI_USB_INTERFACE_H

#include "usb/device.h"
#include "usb/endpoint.h"

#define USB_INTERFACE(number, endpoints, type, subclass, protocol, name)                           \
    9, 4, number, 0, endpoints, type, subclass, protocol, name
#define USB_ENDPOINT(address, type, size, interval) 7, 5, address, type, size, 0, interval

void usb_set_part(uint8_t port, unsigned slot, UsbPart builder);
unsigned usb_configuration(unsigned port, uint8_t *output);

#endif
