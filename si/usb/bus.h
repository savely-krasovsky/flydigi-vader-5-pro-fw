#ifndef SI_USB_BUS_H
#define SI_USB_BUS_H

#include "system/event.h"
#include "system/interrupt.h"

#include "usb/device.h"
#include "usb/endpoint.h"
#include <stdbool.h>

enum { USB_CONNECT = 1u << 11 };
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

void usb_device_dispatch(SystemEvent *event, void *context);
void usb_mode(uint8_t port, unsigned classes);
void usb_bus_reset(UsbDevice *device);
void usb_resume_reset(void);
INTERRUPT void usb_irq(void);

#endif
