#include "usb/interface.h"
#include "driver/br23.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "usb/hid.h"
#include "usb/hid_setup.h"
#include "usb/controller.h"
#include <string.h>

/* The setup assertion and both registration calls use short branches. */
#pragma code_seg(".text")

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

unsigned hid_configure(unsigned port, uint8_t *output, unsigned *interface)
{
    (void)port;
    if (controller.mode == MODE_XINPUT)
        memcpy(output, catalog.reports.xinput_interfaces, sizeof xinput_interfaces);
    else
        memcpy(output, catalog.hid_interface, sizeof hid_interface);
    output[2] = *interface;
    if (usb_register_setup(*interface, hid_setup) != *interface ||
        usb_register_reset(*interface, hid_reset) != *interface)
        cpu_assert_debug();
    if (controller.mode == MODE_USB_COMPOSITE) {
        ++*interface;
        if (usb_register_setup(*interface, hid_aux_setup) != *interface)
            cpu_assert_debug();
    }
    bool xinput = controller.mode == MODE_XINPUT;
    unsigned size = xinput ? sizeof catalog.reports.xinput_report_descriptor
                           : sizeof catalog.reports.switch_report_descriptor;
    output[16] = size;
    output[17] = size >> 8;
    ++*interface;
    return xinput ? sizeof xinput_interfaces : sizeof hid_interface;
}

#pragma code_seg()

void hid_reset(UsbDevice *device, unsigned interface)
{
    (void)device;
    (void)interface;
    USB_CONTROL |= USB_EP_DISABLE(2);
    /* Reset runs in the USB interrupt and clears the shared flags in two writes. */
    volatile uint32_t *flags = &controller.flags;
    *flags &= ~(1u << 9);
    *flags &= ~USB_ADDRESS_SET;
}

unsigned hid_aux_setup(UsbDevice *device, UsbRequest *request)
{
    return dispatch_hid(device, request, false);
}
