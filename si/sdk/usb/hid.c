#include "usb/hid.h"
#include "driver/usb.h"
#include "usb/config.h"
#include "usb/receive.h"
#include "usb/usb_state.h"

void hid_open_endpoints(void)
{
    usb_g_ep_config(0, USB_IN | USB_REPORT_IN, USB_INTERRUPT, false, usb_bulk.tx, USB_PACKET_SIZE);
    /* The mode can change while EP1 is being opened. */
    if (hid_has_auxiliary_interface())
        usb_g_ep_config(0, USB_IN | USB_AUX_IN, USB_INTERRUPT, false, usb_aux_tx, USB_PACKET_SIZE);
    usb_set_completion(0, USB_REPORT_OUT, hid_receive);
    usb_g_ep_config(0, USB_REPORT_OUT, USB_INTERRUPT, true, hid_rx, USB_PACKET_SIZE);
    usb_enable_ep(0, USB_REPORT_OUT);
    usb_enable_ep(0, USB_REPORT_IN);
}

void hid_expect_report(UsbDevice *device)
{
    if (usb_state.workspace)
        device->receive = hid_set_report;
}
