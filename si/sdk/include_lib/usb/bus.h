#ifndef SI_USB_BUS_H
#define SI_USB_BUS_H

#include "usb/device.h"
#include "usb/endpoint.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { USB_MASS_STORAGE = 1, USB_HID = 8 };

typedef struct {
    UsbEndpoints endpoints;
    UsbWorkspace workspace;
} UsbAllocation;

typedef struct {
    UsbAllocation *memory;
} UsbPort;

_Static_assert(sizeof(UsbPort) == 4 && sizeof(UsbAllocation) == 688 &&
                   offsetof(UsbAllocation, workspace) == 104,
               "USB port allocation");

bool usb_reserve_memory(UsbPort *port);
void usb_free_memory(UsbPort *port);

/* The driver takes a port table. This board exposes only port zero. */
void usb_prepare_port(UsbPort *ports, uint8_t port);
void usb_release_port(UsbPort *ports, uint8_t port);

void usb_bus_reset(UsbDevice *device);
void usb_resume(void);

/* Notify the application of one USB_EVENT_*. On reset and resume a true
 * result requests a restart of the chip. */
bool usb_bus_event(unsigned event);

#endif
