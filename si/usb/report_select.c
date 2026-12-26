#include "usb/hid.h"
#include "reconstruction/ram.h"
#include "reconstruction/report_catalog.h"

/* BR23 groups the selectors and primary SETUP handler in one short-call
 * section. The auxiliary interface and generic EP0 staging use long calls. */
#pragma code_seg(".text.hid_descriptor_length")

typedef struct {
    const uint8_t *data;
    unsigned size;
} Report;

static inline Report active_report(void)
{
    return controller.mode == MODE_XINPUT
               ? (Report){report_catalog.xinput_report_descriptor,
                          sizeof report_catalog.xinput_report_descriptor}
               : (Report){report_catalog.switch_report_descriptor,
                          sizeof report_catalog.switch_report_descriptor};
}

static inline Report interface_report(unsigned interface)
{
    enum { GAMEPAD = 0, XINPUT_SECURITY = 3 };
    switch (interface) {
        case GAMEPAD:
            return active_report();
        case XINPUT_SECURITY:
            /* The security interface also serves the active gamepad map. */
            return active_report();
        default:
            return (Report){NULL, 0};
    }
}

unsigned hid_descriptor_length(unsigned interface)
{
    return interface_report(interface).size;
}

const uint8_t *hid_descriptor(unsigned interface)
{
    return interface_report(interface).data;
}

void hid_expect_report(UsbDevice *device)
{
    if (controller.usb)
        device->receive = hid_set_report;
}

#pragma code_seg()
