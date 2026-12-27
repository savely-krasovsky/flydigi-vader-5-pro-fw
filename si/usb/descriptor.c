#include "usb/interface.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "usb/control.h"
#include <string.h>

static unsigned string_descriptor(UsbDevice *device, uint8_t *phase, uint8_t index)
{
    uint8_t *buffer = device->buffer;
    switch (index) {
        case 0:
            memcpy(buffer, catalog.literals.language_id, sizeof catalog.literals.language_id);
            break;
        case 1:
            memcpy(buffer, catalog.usb_manufacturer, sizeof catalog.usb_manufacturer);
            break;
        case 2:
            if (controller.mode == MODE_XINPUT)
                memcpy(buffer, catalog.xinput_product, sizeof catalog.xinput_product);
            else
                memcpy(buffer, catalog.usb_product, sizeof catalog.usb_product);
            break;
        case 3:
            memcpy(buffer, catalog.usb_serial, sizeof catalog.usb_serial);
            break;
        case 0xee:
            memcpy(buffer, catalog.usb_os_string, sizeof catalog.usb_os_string);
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
            length = sizeof catalog.xinput_device;
            if (controller.mode == MODE_XINPUT)
                memcpy(buffer, catalog.xinput_device, length);
            else
                memcpy(buffer, catalog.switch_device, length);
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
        usb_stage(device, request, buffer, length);
}
