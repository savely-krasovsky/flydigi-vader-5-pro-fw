#ifndef SI_USB_INTERFACE_H
#define SI_USB_INTERFACE_H

#include "usb/device.h"
#include "usb/endpoint.h"

#define USB_INTERFACE(number, endpoints, type, subclass, protocol, name)                           \
    9, 4, number, 0, endpoints, type, subclass, protocol, name
#define USB_ENDPOINT(address, type, size, interval) 7, 5, address, type, size, 0, interval

void usb_descriptor(UsbDevice *device, const UsbRequest *request);
UsbPart *usb_set_part(unsigned port, unsigned slot, UsbPart builder);
unsigned usb_configuration(unsigned port, uint8_t *output);

unsigned hid_configure(unsigned port, uint8_t *output, unsigned *interface);
unsigned hid_setup(UsbDevice *device, UsbRequest *request);
unsigned hid_aux_setup(UsbDevice *device, UsbRequest *request);
void hid_reset(UsbDevice *device, unsigned interface);

extern const uint8_t hid_interface[32], xinput_interfaces[130];

#endif
