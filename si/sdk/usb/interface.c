#include "usb/interface.h"
#include "base/state.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "usb/descriptor.h"
#include "usb/usb_state.h"
#include <string.h>

MODULE_STATE UsbPart usb_parts[1][USB_INTERFACES + 1];

void usb_set_part(uint8_t port, unsigned slot, UsbPart builder)
{
    if (slot > USB_INTERFACES) {
        memset((void *)usb_parts[port], 0, sizeof usb_parts[port]);
        return;
    }
    usb_parts[port][slot] = builder;
}

unsigned usb_configuration(unsigned port, uint8_t *output)
{
    unsigned interfaces = 0;
    memcpy(output, usb_configuration_header(), USB_CONFIG_HEADER_SIZE);
    uint8_t *next = output + USB_CONFIG_HEADER_SIZE;
    UsbPart *parts = usb_parts[port];
    for (int i = 0; i < USB_INTERFACES && parts[i]; ++i) {
        unsigned size = parts[i](port, next, &interfaces);
        if (!size) {
            p33_soft_reset();
            return 0;
        }
        next += size;
        if ((unsigned)(next - output) > sizeof usb_state.workspace->data)
            return 0;
    }
    unsigned length = next - output;
    output[2] = length;
    output[3] = length >> 8;
    output[4] = interfaces;
    return length;
}
