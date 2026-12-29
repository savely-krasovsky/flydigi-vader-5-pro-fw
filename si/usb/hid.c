#include "usb/hid.h"
#include "driver/usb.h"
#include "kernel/fault.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "usb/endpoint_config.h"
#include "usb/hid_setup.h"
#include "usb/receive.h"
#include "usb/reports.h"
#include "usb/usb_state.h"
#include <string.h>

/* Where a configuration keeps the bytes that depend on the mode. */
enum { INTERFACE_NUMBER = 2, REPORT_LENGTH = 16 };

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
    usb_disable_endpoint(USB_REPORT_OUT);
    /* Reset runs in the USB interrupt and clears the shared flags in two writes. */
    link_flags_clear(1u << 9); /* Nothing sets or reads this bit. */
    link_flags_clear(USB_ADDRESS_SET);
}

void hid_open_endpoints(void)
{
    usb_open_endpoint(USB_IN | USB_REPORT_IN, USB_INTERRUPT, false, usb_bulk.tx);
    if (mode_state()->mode == MODE_USB_COMPOSITE)
        usb_open_endpoint(USB_IN | USB_AUX_IN, USB_INTERRUPT, false, usb_aux_tx);
    usb_state.rx[USB_REPORT_OUT] = hid_receive;
    usb_open_endpoint(USB_REPORT_OUT, USB_INTERRUPT, true, hid_rx);
    usb_enable_endpoint(USB_REPORT_OUT);
    usb_enable_endpoint(USB_REPORT_IN);
}

void hid_expect_report(UsbDevice *device)
{
    if (usb_state.workspace)
        device->receive = hid_set_report;
}
