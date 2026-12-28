#include "control/gamepad.h"
#include "feedback/rumble.h"
#include "reconstruction/ram.h"
#include "switch/report.h"
#include "usb/hid.h"
#include <string.h>

void hid_process(void)
{
    uint8_t ready = controller.hid_ready_mask;
    if (!ready)
        return;
    uint8_t *report = controller.hid_output;
    if (ready & HID_FIRST_READY) {
        memcpy(report, controller.hid_mailbox[0], USB_PACKET_SIZE);
        controller.hid_ready_mask &= ~HID_FIRST_READY;
    } else if (ready & HID_SECOND_READY) {
        memcpy(report, controller.hid_mailbox[1], USB_PACKET_SIZE);
        controller.hid_ready_mask &= ~HID_SECOND_READY;
    } else {
        controller.hid_ready_mask = 0;
    }

    switch (controller.mode) {
        case MODE_XINPUT:
            if (report[0] == 0 && report[1] == 8)
                rumble_update(report[3], report[4]);
            break;
        case MODE_HID:
            if (report[0] == 1) {
                controller.profile_mask = report[2];
                controller.flags |= PEER_LINKED;
            } else if (report[0] == 2) {
                rumble_update(report[3], report[2]);
            }
            break;
        default:
            switch_usb_output(report);
            break;
    }
}
