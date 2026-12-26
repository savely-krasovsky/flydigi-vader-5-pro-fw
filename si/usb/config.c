#include "usb/interface.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include <string.h>

static const uint8_t configuration_headers[][9] = {
    {9, USB_DESC_CONFIGURATION, 0, 0, 2, 1, 0, 0x80, 350 / 2},
    {9, USB_DESC_CONFIGURATION, 0, 0, 0, 1, 0, 0x80, 500 / 2}};

UsbPart *usb_set_part(unsigned port, unsigned slot, UsbPart builder)
{
    UsbPart *parts = controller.usb_parts + port * USB_INTERFACES;
    /* Slot five aliases the next word, as in setup registration. */
    if (slot <= USB_INTERFACES) {
        uintptr_t address = (uintptr_t)parts + slot * sizeof(builder);
        *(UsbPart *)address = builder;
    } else
        memset(parts, 0, sizeof controller.usb_parts);
    return parts;
}

unsigned usb_configuration(unsigned port, uint8_t *output)
{
    unsigned interfaces = 0;
    const uint8_t *header = configuration_headers[controller.mode != MODE_USB_COMPOSITE];
    memcpy(output, header, sizeof configuration_headers[0]);
    uint8_t *next = output + sizeof configuration_headers[0];
    UsbPart *parts = controller.usb_parts + port * USB_INTERFACES;
    for (unsigned i = 0; i < USB_INTERFACES && parts[i]; ++i) {
        unsigned size = parts[i](port, next, &interfaces);
        if (!size) {
            p33_reset();
            return 0;
        }
        next += size;
        if (next - output > (int)sizeof controller.usb->data)
            return 0;
    }
    unsigned length = next - output;
    output[2] = length;
    output[3] = length >> 8;
    output[4] = interfaces;
    return length;
}
