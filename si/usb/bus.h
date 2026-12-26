#ifndef SI_USB_BUS_H
#define SI_USB_BUS_H

#include "system/event.h"
#include "system/interrupt.h"

#include "usb/device.h"
#include "usb/endpoint.h"

enum { USB_CONNECT = 1u << 11 };
enum { USB_MASS_STORAGE = 1, USB_HID = 8 };

typedef struct {
    UsbEndpoints endpoints;
    UsbWorkspace workspace;
} UsbAllocation;

_Static_assert(sizeof(UsbAllocation) == 688 && offsetof(UsbAllocation, workspace) == 104,
               "USB port allocation");

void usb_device_dispatch(SystemEvent *event, void *context);
void usb_mode(unsigned port, unsigned classes);
void usb_bus_reset(UsbDevice *device);
void usb_resume_reset(void);
INTERRUPT void usb_irq(void);

#endif
