#include "usb/device.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "usb/control.h"
#include <string.h>

/* Both registration functions accept slot five, one beyond the dispatch
 * table. */

unsigned usb_register_setup(unsigned interface, UsbHandler handler)
{
    if (interface > USB_INTERFACES)
        return 0;
    UsbWorkspace *usb = controller.usb;
    if (usb) {
        uintptr_t slot = (uintptr_t)usb->handlers + interface * sizeof(handler);
        *(UsbHandler *)slot = handler;
    }
    return interface;
}

uint8_t *usb_stage(UsbDevice *device, unsigned requested, const void *data, unsigned size)
{
    device->phase = USB_DATA_IN;
    uint8_t *buffer = device->buffer;
    device->remaining = requested;
    device->cursor = buffer;
    if (device->remaining > size) {
        device->remaining = size;
        device->send_zero = 1;
    } else {
        device->send_zero = 0;
    }
    if (buffer != data && device->remaining)
        memcpy(buffer, data, device->remaining);
    return buffer;
}
