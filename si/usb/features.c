#include "usb/hid.h"
#include "usb/control.h"
#include "reconstruction/ram.h"
#include <string.h>

enum {
    OUTPUT_RUMBLE = 0x0201,
    FEATURE_PAIR = 0x0313,
    FEATURE_MODE = 0x03f4,
    FEATURE_ADDRESS = 0x03f5,
    USB_FEATURE_ENABLED = 1u << 11,
    USB_ADDRESS_SET = 1u << 0
};

void hid_expect_report(UsbDevice *device)
{
    if (controller.usb)
        device->receive = hid_set_report;
}

void usb_control_read(uint8_t *destination, unsigned length)
{
    UsbEndpoints *endpoints = controller.endpoints[0];
    if (endpoints)
        memcpy(destination, endpoints->control, length);
}

/* The OUT callback receives one control packet after SET_REPORT. */
unsigned hid_set_report(UsbDevice *device, UsbRequest *request)
{
    uint8_t report[USB_CONTROL_PACKET];
    controller.hid_control = *device;
    usb_control_read(report, request->length);
    switch (request->value) {
        case OUTPUT_RUMBLE:
            if (!report[0]) {
                controller.motors[MOTOR_RIGHT] = report[2] ? 255 : 0;
                controller.motors[MOTOR_LEFT] = report[4] >= 64 ? report[4] : 0;
            }
            break;
        case FEATURE_PAIR:
            for (unsigned i = 0; i < sizeof controller.peer_address; i++)
                controller.peer_address[5 - i] = report[1 + i];
            memcpy(controller.link_key, report + 7, sizeof controller.link_key);
            controller.saved_options[0] = 0x55;
            break;
        case FEATURE_ADDRESS:
            for (unsigned i = 0; i < sizeof controller.peer_address; i++)
                if (controller.peer_address[i] != report[2 + i])
                    controller.peer_address[i] = report[2 + i];
            if (controller.peer_address[0] == 0x55 && controller.peer_address[1] == 0xaa) {
                controller.flags |= USB_ADDRESS_SET;
                controller.profile_dirty = 0;
            }
            break;
        case FEATURE_MODE:
            if (report[1] == 11)
                controller.flags &= ~USB_FEATURE_ENABLED;
            else
                controller.flags |= USB_FEATURE_ENABLED;
            break;
    }
    return 0;
}
