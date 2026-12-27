#include "usb/interface.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include <string.h>

static const uint8_t configuration_headers[][9] = {
    {9, USB_DESC_CONFIGURATION, 0, 0, 2, 1, 0, 0x80, 350 / 2},
    {9, USB_DESC_CONFIGURATION, 0, 0, 0, 1, 0, 0x80, 500 / 2}};

void usb_set_part(uint8_t port, unsigned slot, UsbPart builder)
{
    if (slot > USB_INTERFACES) {
        memset(controller.usb_parts[port], 0, sizeof controller.usb_parts[port]);
        return;
    }
    UsbPart *slots = controller.usb_registration + port * USB_INTERFACES;
    slots[slot] = builder;
}

#pragma code_seg(".text.mass_start")
unsigned usb_configuration(unsigned port, uint8_t *output)
{
    unsigned interfaces = 0;
    const uint8_t *header =
        controller.mode == MODE_USB_COMPOSITE ? configuration_headers[0] : configuration_headers[1];
    memcpy(output, header, sizeof configuration_headers[0]);
    uint8_t *next = output + sizeof configuration_headers[0];
    UsbPart *parts = controller.usb_parts[port];
    for (int i = 0; i < USB_INTERFACES && parts[i]; ++i) {
        unsigned size = parts[i](port, next, &interfaces);
        if (!size) {
            p33_reset();
            return 0;
        }
        next += size;
        if ((unsigned)(next - output) > sizeof controller.usb->data)
            return 0;
    }
    unsigned length = next - output;
    output[2] = length;
    output[3] = length >> 8;
    output[4] = interfaces;
    return length;
}
#pragma code_seg()
