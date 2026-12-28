#ifndef SI_USB_DEVICE_H
#define SI_USB_DEVICE_H

#include "system/event.h"
#include <stddef.h>
#include <stdint.h>

enum { USB_DEFAULT = 2, USB_ADDRESSED = 3, USB_CONFIGURED = 4 };
enum { USB_IDLE, USB_DATA_IN, USB_DATA_OUT, USB_STALL, USB_ADDRESS_PENDING };
enum { USB_STANDARD = 0, USB_CLASS = 0x20, USB_VENDOR = 0x40, USB_TYPE_MASK = 0x60 };
enum {
    USB_GET_STATUS,
    USB_CLEAR_FEATURE,
    USB_SET_FEATURE = 3,
    USB_SET_ADDRESS = 5,
    USB_GET_DESCRIPTOR,
    USB_SET_DESCRIPTOR,
    USB_GET_CONFIGURATION,
    USB_SET_CONFIGURATION,
    USB_GET_INTERFACE,
    USB_SET_INTERFACE
};
enum {
    USB_DESC_DEVICE = 1,
    USB_DESC_CONFIGURATION,
    USB_DESC_STRING,
    USB_DESC_HID = 0x21,
    USB_DESC_REPORT
};
enum { USB_INTERFACES = 5, USB_CONTROL_PACKET = 64 };

/* SETUP packets are wire data. The three little-endian words must
 * also be readable from a byte-aligned control buffer. */
typedef struct {
    uint8_t type, request;
    uint16_t value, index, length;
} __attribute__((packed)) UsbRequest;

typedef struct UsbDevice UsbDevice;
typedef unsigned (*UsbHandler)(UsbDevice *, UsbRequest *);
typedef void (*UsbCompletion)(UsbDevice *device, unsigned endpoint);
typedef unsigned (*UsbPart)(unsigned port, uint8_t *buffer, unsigned *interface);
typedef void (*UsbReset)(UsbDevice *, unsigned interface);

struct UsbDevice {
    uint8_t address, phase;
    uint16_t remaining;
    uint8_t *buffer, *cursor;
    UsbHandler setup, receive;
    uint8_t state, send_zero, flags, reserved;
};

typedef struct {
    uint8_t data[512];
    UsbDevice device;
    UsbRequest request;
    UsbHandler handlers[USB_INTERFACES];
    UsbReset reset[USB_INTERFACES];
} UsbWorkspace;

_Static_assert(sizeof(UsbRequest) == 8 && _Alignof(UsbRequest) == 1 &&
                   offsetof(UsbRequest, value) == 2 && offsetof(UsbRequest, index) == 4 &&
                   offsetof(UsbRequest, length) == 6,
               "setup request");
_Static_assert(sizeof(UsbDevice) == 24 && offsetof(UsbDevice, state) == 20 &&
                   offsetof(UsbDevice, flags) == 22,
               "EP0 state");
_Static_assert(sizeof(UsbWorkspace) == 584 && offsetof(UsbWorkspace, device) == 512 &&
                   offsetof(UsbWorkspace, request) == 536 && offsetof(UsbWorkspace, reset) == 564,
               "USB workspace");

unsigned usb_register_setup(unsigned interface, UsbHandler handler);
unsigned usb_register_reset(unsigned interface, UsbReset handler);
unsigned usb_read_power(void);
void usb_write_power(unsigned value);
void usb_enable_events(unsigned mask);
void usb_disable(void);
void usb_set_address(unsigned address);
void usb_resume(void);
void usb_suspend(void);

/* Provided by control/: ends the Bluetooth connection before a mode reset. */
void usb_release_radio(void);

void usb_events_reset(void);

void usb_device_dispatch(SystemEvent *event, void *context);

void mass_open_media(const char *name);

#endif
