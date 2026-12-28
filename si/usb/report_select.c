#include "system/mode_state.h"
#include "usb/hid.h"
#include "usb/hid_setup.h"
#include "usb/interface.h"
#include "usb/usb_state.h"

typedef struct {
    const uint8_t *data;
    unsigned size;
} Report;

static inline Report active_report(void)
{
    return mode_state()->mode == MODE_XINPUT
               ? (Report){xinput_report_descriptor, sizeof xinput_report_descriptor}
               : (Report){switch_report_descriptor, sizeof switch_report_descriptor};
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
    if (usb_state.workspace)
        device->receive = hid_set_report;
}
