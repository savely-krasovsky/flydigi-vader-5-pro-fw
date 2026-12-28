#include "usb/interface.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "kernel/fault.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "usb/controller.h"
#include "usb/hid.h"
#include "usb/hid_setup.h"
#include "usb/reports.h"
#include "usb/usb_state.h"
#include <string.h>

/* Where a configuration keeps the bytes that depend on the mode. */
enum { INTERFACE_NUMBER = 2, REPORT_LENGTH = 16 };

/* Half the current in milliamperes that the pad may take from the port. */
#define MAX_POWER(milliamperes) ((milliamperes) / 2)

unsigned hid_configure(unsigned port, uint8_t *output, unsigned *interface)
{
    (void)port;
    if (mode_state()->mode == MODE_XINPUT)
        memcpy(output, xinput_interfaces, sizeof xinput_interfaces);
    else
        memcpy(output, hid_interface, sizeof hid_interface);
    output[INTERFACE_NUMBER] = *interface;
    if (usb_register_setup(*interface, hid_setup) != *interface ||
        usb_register_reset(*interface, hid_reset) != *interface)
        cpu_assert_debug();
    if (mode_state()->mode == MODE_USB_COMPOSITE) {
        ++*interface;
        if (usb_register_setup(*interface, hid_aux_setup) != *interface)
            cpu_assert_debug();
    }
    bool xinput = mode_state()->mode == MODE_XINPUT;
    unsigned size = xinput ? sizeof xinput_report_descriptor : sizeof switch_report_descriptor;
    output[REPORT_LENGTH] = size;
    output[REPORT_LENGTH + 1] = size >> 8;
    ++*interface;
    return xinput ? sizeof xinput_interfaces : sizeof hid_interface;
}

void hid_reset(UsbDevice *device, unsigned interface)
{
    (void)device;
    (void)interface;
    USB_CONTROL |= USB_EP_DISABLE(USB_REPORT_OUT);
    /* Reset runs in the USB interrupt and clears the shared flags in two writes. */
    link_flags_clear(1u << 9); /* Nothing sets or reads this bit. */
    link_flags_clear(USB_ADDRESS_SET);
}

MODULE_STATE UsbPart usb_parts[1][USB_INTERFACES + 1];
static const uint8_t configuration_headers[][9] = {
    {9, USB_DESC_CONFIGURATION, 0, 0, 2, 1, 0, 0x80, MAX_POWER(350)},
    {9, USB_DESC_CONFIGURATION, 0, 0, 0, 1, 0, 0x80, MAX_POWER(500)}};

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
    const uint8_t *header = mode_state()->mode == MODE_USB_COMPOSITE ? configuration_headers[0]
                                                                     : configuration_headers[1];
    memcpy(output, header, sizeof configuration_headers[0]);
    uint8_t *next = output + sizeof configuration_headers[0];
    UsbPart *parts = usb_parts[port];
    for (int i = 0; i < USB_INTERFACES && parts[i]; ++i) {
        unsigned size = parts[i](port, next, &interfaces);
        if (!size) {
            p33_reset();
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

/* EP0 falls through to the generic control handler. The board handles
 * EP1 IN separately and uses this table to recognize the OUT endpoint. */
static const UsbEndpointRole endpoint_direction[USB_ENDPOINTS + 1] = {
    EP_CONTROL, EP_UNAVAILABLE, EP_OUT, EP_UNAVAILABLE, EP_UNAVAILABLE};
_Static_assert(sizeof endpoint_direction == 20, "USB endpoint directions");
UsbEndpointRole usb_endpoint_role(uint8_t endpoint)
{
    return endpoint <= USB_ENDPOINTS ? endpoint_direction[endpoint] : EP_UNAVAILABLE;
}

bool usb_accepts_output(UsbEndpointRole role, uint8_t endpoint)
{
    return role == EP_OUT && endpoint != USB_REPORT_IN;
}
