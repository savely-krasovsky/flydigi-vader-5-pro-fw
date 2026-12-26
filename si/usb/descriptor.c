#include "usb/interface.h"
#include "reconstruction/literals.h"
#include "reconstruction/ram.h"
#include "usb/control.h"
#include <string.h>

/* String descriptors contain byte-aligned UTF-16LE text. The C terminator
 * supplies the high byte of the last code unit. */
#define USB_STRING(symbol, bytes)                                                                  \
    static const struct {                                                                          \
        uint8_t length, type;                                                                      \
        char text[sizeof(bytes)];                                                                  \
    } symbol = {sizeof(bytes) + 2, USB_DESC_STRING, bytes}

USB_STRING(usb_manufacturer, "N\0i\0n\0t\0e\0n\0d\0o\0 \0C\0o\0.\0,\0 \0L\0t\0d\0.");
USB_STRING(usb_product, "P\0r\0o\0 \0C\0o\0n\0t\0r\0o\0l\0l\0e\0r");
USB_STRING(xinput_product, "X\0B\0O\0X\0 \0003\0006\0000\0 \0F\0o\0r\0 \0W\0i\0n\0d\0o\0w\0s");
USB_STRING(usb_serial, "0\0000\0000\0000\0000\0000\0000\0000\0000\0000\0000\0001");
USB_STRING(usb_os_string, "W\0i\0r\0e\0l\0e\0s\0s\0 \0C\0o\0n\0t\0r\0o\0l\0l\0e\0r");

typedef struct {
    uint8_t length, type;
    uint16_t usb;
    uint8_t device_class, subclass, protocol, packet_size;
    uint16_t vendor, product, release;
    uint8_t manufacturer, name, serial, configurations;
} DeviceDescriptor;

_Static_assert(sizeof(DeviceDescriptor) == 18 && offsetof(DeviceDescriptor, vendor) == 8,
               "USB device descriptor");

static const DeviceDescriptor xinput_device = {sizeof(DeviceDescriptor),
                                               USB_DESC_DEVICE,
                                               0x110,
                                               255,
                                               255,
                                               255,
                                               USB_CONTROL_PACKET,
                                               0x045e,
                                               0x028e,
                                               0x0572,
                                               0,
                                               2,
                                               3,
                                               1};
static const DeviceDescriptor switch_device = {sizeof(DeviceDescriptor),
                                               USB_DESC_DEVICE,
                                               0x110,
                                               0,
                                               0,
                                               0,
                                               USB_CONTROL_PACKET,
                                               0x057e,
                                               0x2009,
                                               0x0200,
                                               1,
                                               2,
                                               3,
                                               1};

static unsigned string_descriptor(UsbDevice *device, uint8_t index)
{
    uint8_t *buffer = device->buffer;
    switch (index) {
        case 0:
            memcpy(buffer, literals.language_id, sizeof literals.language_id);
            break;
        case 1:
            memcpy(buffer, &usb_manufacturer, sizeof usb_manufacturer);
            break;
        case 2:
            if (controller.mode == MODE_XINPUT)
                memcpy(buffer, &xinput_product, sizeof xinput_product);
            else
                memcpy(buffer, &usb_product, sizeof usb_product);
            break;
        case 3:
            memcpy(buffer, &usb_serial, sizeof usb_serial);
            break;
        case 0xee:
            memcpy(buffer, &usb_os_string, sizeof usb_os_string);
            break;
        default:
            device->phase = USB_STALL;
            buffer[0] = 0;
            break;
    }
    return buffer[0];
}

void usb_descriptor(UsbDevice *device, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    unsigned length;
    switch (request->value >> 8) {
        case USB_DESC_DEVICE:
            length = sizeof(DeviceDescriptor);
            memcpy(buffer, controller.mode == MODE_XINPUT ? &xinput_device : &switch_device,
                   length);
            break;
        case USB_DESC_CONFIGURATION:
            length = usb_configuration(0, buffer);
            break;
        case USB_DESC_STRING:
            length = string_descriptor(device, request->value);
            break;
        default:
            return;
    }
    if (length)
        usb_stage(device, request, buffer, length);
}
