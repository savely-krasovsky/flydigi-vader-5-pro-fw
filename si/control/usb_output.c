#include "base/state.h"
#include "control/gamepad.h"
#include "feedback/rumble.h"
#include "switch/report.h"
#include "system/flags.h"
#include "system/indicator.h"
#include "system/mode_state.h"
#include "usb/hid.h"
#include <string.h>

MODULE_STATE uint8_t hid_output_report[USB_PACKET_SIZE];

void hid_process(void)
{
    uint8_t *report = hid_output_report;
    if (!hid_take_report(report))
        return;

    switch (mode_state()->mode) {
        case MODE_XINPUT:
            if (report[0] == 0 && report[1] == 8)
                rumble_update(report[3], report[4]);
            break;
        case MODE_HID:
            if (report[0] == 1) {
                indicator_set_profile_mask(report[2]);
                link_flags_set(PEER_LINKED);
            } else if (report[0] == 2) {
                rumble_update(report[3], report[2]);
            }
            break;
        default:
            switch_usb_output(report);
            break;
    }
}
