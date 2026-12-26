#ifndef SI_USB_DEVICE_H
#define SI_USB_DEVICE_H

#include <stddef.h>
#include <stdint.h>

enum { USB_DEFAULT = 2, USB_ADDRESSED = 3, USB_CONFIGURED = 4 };
enum { USB_IDLE, USB_DATA_IN, USB_DATA_OUT };
enum { USB_INTERFACES = 5, USB_CONTROL_PACKET = 64 };

typedef struct {
    uint8_t type, request;
    uint16_t value, index, length;
} UsbRequest;

typedef struct UsbDevice UsbDevice;
typedef unsigned (*UsbHandler)(UsbDevice *, UsbRequest *);
typedef void (*UsbReset)(UsbDevice *, unsigned interface);

struct UsbDevice {
    uint8_t address, phase;
    uint16_t remaining;
    uint8_t *buffer, *cursor;
    UsbHandler setup, receive;
    uint8_t state, send_zero, device_class, flags;
};

typedef struct {
    uint8_t data[512];
    UsbDevice device;
    UsbRequest request;
    UsbHandler handlers[USB_INTERFACES];
    UsbReset reset[USB_INTERFACES];
} UsbWorkspace;

_Static_assert(sizeof(UsbRequest) == 8 && offsetof(UsbRequest, length) == 6, "setup request");
_Static_assert(sizeof(UsbDevice) == 24 && offsetof(UsbDevice, state) == 20, "EP0 state");
_Static_assert(sizeof(UsbWorkspace) == 584 && offsetof(UsbWorkspace, device) == 512 &&
                   offsetof(UsbWorkspace, request) == 536 && offsetof(UsbWorkspace, reset) == 564,
               "USB workspace");

unsigned usb_register_setup(unsigned interface, UsbHandler handler);
unsigned usb_register_reset(unsigned interface, UsbReset handler);
void usb_disable(void);
void usb_set_address(unsigned address);
void usb_bus_reset(UsbDevice *device);
void usb_resume(void);
void usb_suspend(void);

#endif
