#include "usb/interface.h"
#include "driver/br23.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "usb/hid.h"
#include "usb/controller.h"
#include <string.h>

enum {
    XINPUT_VENDOR = 0xff,
    XINPUT_CLASS = 0x5d,
    XINPUT_CONTROL = 1,
    XINPUT_ACCESSORY = 2,
    XINPUT_AUDIO = 3,
    XINPUT_SECURITY = 0xfd
};

// clang-format off
const uint8_t hid_interface[] = {
    USB_INTERFACE(0, 2, 3, 0, 0, 0),
    9, USB_DESC_HID, 0x11, 1, 0, 1, USB_DESC_REPORT, 203, 0,
    USB_ENDPOINT(USB_IN | 1, USB_INTERRUPT, USB_PACKET_SIZE, 8),
    USB_ENDPOINT(2, USB_INTERRUPT, USB_PACKET_SIZE, 8)
};

const uint8_t xinput_interfaces[] = {
    USB_INTERFACE(0, 2, XINPUT_VENDOR, XINPUT_CLASS, XINPUT_CONTROL, 0),
    17, 0x21, 0x10, 1, 1, 0x25, 0x81, 20, 3, 3, 3, 4, 19, 2, 8, 3, 3,
    USB_ENDPOINT(USB_IN | 1, USB_INTERRUPT, 32, 1),
    USB_ENDPOINT(2, USB_INTERRUPT, 32, 8),
    USB_INTERFACE(1, 2, XINPUT_VENDOR, XINPUT_CLASS, XINPUT_AUDIO, 0),
    27, 0x21, 0, 1, 1, 1, 0x83, 64, 1, 4, 32, 22, 0x85, 0, 0, 0, 0, 0, 0,
    22, 5, 0, 0, 0, 0, 0, 0,
    USB_ENDPOINT(USB_IN | 3, USB_INTERRUPT, 32, 2),
    USB_ENDPOINT(4, USB_INTERRUPT, 32, 4),
    USB_INTERFACE(2, 1, XINPUT_VENDOR, XINPUT_CLASS, XINPUT_ACCESSORY, 0),
    9, 0x21, 0, 1, 1, 0x22, 0x86, 7, 0,
    USB_ENDPOINT(USB_IN | 6, USB_INTERRUPT, 32, 16),
    USB_INTERFACE(3, 0, XINPUT_VENDOR, XINPUT_SECURITY, 0x13, 4),
    6, 0x41, 0, 1, 1, 3
};
// clang-format on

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
