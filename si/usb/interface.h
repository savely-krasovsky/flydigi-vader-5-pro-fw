#ifndef SI_USB_INTERFACE_H
#define SI_USB_INTERFACE_H

#include "usb/device.h"
#include "usb/endpoint.h"

#define USB_INTERFACE(number, endpoints, type, subclass, protocol, name)                           \
    9, 4, number, 0, endpoints, type, subclass, protocol, name
#define USB_ENDPOINT(address, type, size, interval) 7, 5, address, type, size, 0, interval

/* Endpoint roles used by the board's standard endpoint filter. */
typedef enum { EP_OUT, EP_CONTROL, EP_UNAVAILABLE = -1 } UsbEndpointRole;

UsbEndpointRole usb_endpoint_role(uint8_t endpoint);
bool usb_accepts_output(UsbEndpointRole role, uint8_t endpoint);

void usb_descriptor(UsbDevice *device, uint8_t *phase, const UsbRequest *request);
void usb_set_part(uint8_t port, unsigned slot, UsbPart builder);
unsigned usb_configuration(unsigned port, uint8_t *output);

unsigned hid_configure(unsigned port, uint8_t *output, unsigned *interface);
unsigned hid_setup(UsbDevice *device, UsbRequest *request);
unsigned hid_aux_setup(UsbDevice *device, UsbRequest *request);
void hid_reset(UsbDevice *device, unsigned interface);

extern const uint8_t hid_interface[32], xinput_interfaces[130];

extern const uint8_t vibration_capabilities[8];
extern const uint8_t hid_input_reply[9];
extern const uint8_t input_capabilities[20];
extern const uint8_t xinput_compatible_id[40];
extern const uint8_t hid_feature_reply[64];
extern const uint8_t xinput_report_descriptor[120];
extern const uint8_t switch_report_descriptor[203];

#endif
