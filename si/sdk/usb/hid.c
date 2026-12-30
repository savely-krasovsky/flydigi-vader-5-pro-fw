#include "usb/hid.h"
#include "driver/usb.h"
#include "usb/config.h"
#include "usb/endpoint_config.h"
#include "usb/receive.h"
#include "usb/usb_state.h"

void hid_open_endpoints(void)
{
    usb_open_endpoint(USB_IN | USB_REPORT_IN, USB_INTERRUPT, false, usb_bulk.tx);
    /* The mode can change while EP1 is being opened. */
    if (hid_has_auxiliary_interface())
        usb_open_endpoint(USB_IN | USB_AUX_IN, USB_INTERRUPT, false, usb_aux_tx);
    usb_set_completion(0, USB_REPORT_OUT, hid_receive);
    usb_open_endpoint(USB_REPORT_OUT, USB_INTERRUPT, true, hid_rx);
    usb_enable_endpoint(USB_REPORT_OUT);
    usb_enable_endpoint(USB_REPORT_IN);
}

void hid_expect_report(UsbDevice *device)
{
    if (usb_state.workspace)
        device->receive = hid_set_report;
}
