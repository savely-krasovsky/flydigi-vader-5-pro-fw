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

/* EP0 falls through to the generic control handler. The board handles
 * EP1 IN separately and uses this table to recognize the OUT endpoint. */
static const UsbEndpointRole endpoint_direction[USB_ENDPOINTS + 1] = {
    EP_CONTROL, EP_UNAVAILABLE, EP_OUT, EP_UNAVAILABLE, EP_UNAVAILABLE};
_Static_assert(sizeof endpoint_direction == 20, "USB endpoint directions");

#pragma code_seg(".text.usb_read_power")
UsbEndpointRole usb_endpoint_role(uint8_t endpoint)
{
    return endpoint <= USB_ENDPOINTS ? endpoint_direction[endpoint] : EP_UNAVAILABLE;
}

bool usb_accepts_output(UsbEndpointRole role, uint8_t endpoint)
{
    return role == EP_OUT && endpoint != 1;
}
#pragma code_seg()
