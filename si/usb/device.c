#include "usb/device.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "usb/control.h"
#include <string.h>

/* Both registration paths accept index five. Preserve the original word
 * write at that boundary, even though dispatch only visits slots 0..4. */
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

unsigned usb_register_reset(unsigned interface, UsbReset handler)
{
    if (interface > USB_INTERFACES)
        return 0;
    UsbWorkspace *usb = controller.usb;
    if (usb) {
        uintptr_t slot = (uintptr_t)usb->reset + interface * sizeof(handler);
        *(UsbReset *)slot = handler;
    }
    return interface;
}

void usb_disable(void)
{
    USB_CONTROL = 0;
    USB_CONTROL1 = 0;
    USB_IO = 0;
    USB_IO1 = 0;
}

/* Only wLength is consumed. BR23 LTO passes the field directly to the
 * shared EP0 helper after seeing all request handlers. */
uint8_t *usb_stage(UsbDevice *device, const UsbRequest *request, const void *data, unsigned size)
{
    device->phase = USB_DATA_IN;
    uint8_t *buffer = device->buffer;
    device->remaining = request->length;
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
