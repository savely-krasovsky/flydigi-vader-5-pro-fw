#include "usb/interface.h"
#include "driver/br23.h"
#include "kernel/fault.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "usb/controller.h"
#include "usb/hid.h"
#include "usb/hid_setup.h"
#include "usb/usb_state.h"
#include <string.h>

unsigned usb_register_reset(unsigned interface, UsbReset handler)
{
    if (interface > USB_INTERFACES)
        return 0;
    UsbWorkspace *usb = usb_state.workspace;
    if (usb) {
        uintptr_t slot = (uintptr_t)usb->reset + interface * sizeof(handler);
        *(UsbReset *)slot = handler;
    }
    return interface;
}

unsigned hid_configure(unsigned port, uint8_t *output, unsigned *interface)
{
    (void)port;
    if (mode_state()->mode == MODE_XINPUT)
        memcpy(output, xinput_interfaces, sizeof xinput_interfaces);
    else
        memcpy(output, hid_interface, sizeof hid_interface);
    output[2] = *interface;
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
    output[16] = size;
    output[17] = size >> 8;
    ++*interface;
    return xinput ? sizeof xinput_interfaces : sizeof hid_interface;
}

void hid_reset(UsbDevice *device, unsigned interface)
{
    (void)device;
    (void)interface;
    USB_CONTROL |= USB_EP_DISABLE(2);
    /* Reset runs in the USB interrupt and clears the shared flags in two writes. */
    link_flags_clear(1u << 9);
    link_flags_clear(USB_ADDRESS_SET);
}

unsigned hid_aux_setup(UsbDevice *device, UsbRequest *request)
{
    return dispatch_hid(device, request, false);
}
