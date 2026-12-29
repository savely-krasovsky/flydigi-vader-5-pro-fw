#include "usb/descriptor.h"
#include "apps/gamepad/state/mode_state.h"
#include "usb/control.h"
#include "usb/interface.h"
#include <stddef.h>
#include <string.h>

/* Half the current in milliamperes that the pad may take from the port. */
#define MAX_POWER(milliamperes) ((milliamperes) / 2)

static const uint8_t configuration_headers[][USB_CONFIG_HEADER_SIZE] = {
    {9, USB_DESC_CONFIGURATION, 0, 0, 2, 1, 0, 0x80, MAX_POWER(350)},
    {9, USB_DESC_CONFIGURATION, 0, 0, 0, 1, 0, 0x80, MAX_POWER(500)}};

const uint8_t *usb_configuration_header(void)
{
    return mode_state()->mode == MODE_USB_COMPOSITE ? configuration_headers[0]
                                                    : configuration_headers[1];
}

/* A string descriptor holds UTF-16LE text without a terminator. */
#define USB_STRING(symbol, value)                                                                  \
    static const struct {                                                                          \
        uint8_t length, type;                                                                      \
        uint16_t text[sizeof(value) / 2 - 1];                                                      \
    }(symbol) = {sizeof(value), USB_DESC_STRING, value}

USB_STRING(usb_manufacturer, u"Nintendo Co., Ltd.");
USB_STRING(usb_product, u"Pro Controller");
USB_STRING(xinput_product, u"XBOX 360 For Windows");
USB_STRING(usb_serial, u"000000000001");
USB_STRING(usb_os_string, u"Wireless Controller");

/* The numbers of the strings. A PC asks for the last one by itself. */
enum { STRING_LANGUAGES, STRING_MANUFACTURER, STRING_PRODUCT, STRING_SERIAL, STRING_OS = 0xee };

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

static const uint8_t language_id[] = {4, USB_DESC_STRING, 0x09, 0x04}; /* US English */

static unsigned string_descriptor(UsbDevice *device, uint8_t *phase, uint8_t index)
{
    uint8_t *buffer = device->buffer;
    switch (index) {
        case STRING_LANGUAGES:
            memcpy(buffer, language_id, sizeof language_id);
            break;
        case STRING_MANUFACTURER:
            memcpy(buffer, &usb_manufacturer, sizeof usb_manufacturer);
            break;
        case STRING_PRODUCT:
            if (mode_state()->mode == MODE_XINPUT)
                memcpy(buffer, &xinput_product, sizeof xinput_product);
            else
                memcpy(buffer, &usb_product, sizeof usb_product);
            break;
        case STRING_SERIAL:
            memcpy(buffer, &usb_serial, sizeof usb_serial);
            break;
        case STRING_OS:
            memcpy(buffer, &usb_os_string, sizeof usb_os_string);
            break;
        default:
            *phase = USB_STALL;
            buffer[0] = 0;
            break;
    }
    return buffer[0];
}

void usb_descriptor(UsbDevice *device, uint8_t *phase, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    unsigned length;
    switch (request->value >> 8) {
        case USB_DESC_DEVICE:
            length = sizeof xinput_device;
            if (mode_state()->mode == MODE_XINPUT)
                memcpy(buffer, &xinput_device, length);
            else
                memcpy(buffer, &switch_device, length);
            break;
        case USB_DESC_CONFIGURATION:
            length = usb_configuration(0, buffer);
            break;
        case USB_DESC_STRING:
            length = string_descriptor(device, phase, request->value);
            break;
        default:
            return;
    }
    if (length)
        usb_stage(device, request->length, buffer, length);
}
