#include "usb/hid.h"
#include "usb/control.h"
#include "reconstruction/ram.h"
#include <string.h>

enum {
    OUTPUT_RUMBLE = 0x0201,
    FEATURE_PAIR = 0x0313,
    FEATURE_MODE = 0x03f4,
    FEATURE_ADDRESS = 0x03f5,
    USB_FEATURE_ENABLED = 1u << 11
};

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
    /* The application task also updates the flags consumed by this IRQ. */
    volatile uint32_t *shared_flags = &controller.flags;
    controller.hid_control = *device;
    usb_control_read(report, request->length);
    switch (request->value) {
        case OUTPUT_RUMBLE:
            if (!report[0]) {
                controller.motors[MOTOR_RIGHT] = report[2] ? 255 : 0;
                controller.motors[MOTOR_LEFT] = report[4] < 64 ? 0 : report[4];
            }
            break;
        case FEATURE_ADDRESS:
            for (unsigned i = 0; i < sizeof controller.peer_address; i++)
                if (controller.peer_address[i] != report[2 + i])
                    controller.peer_address[i] = report[2 + i];
            if (controller.peer_address[0] == 0x55 && controller.peer_address[1] == 0xaa) {
                *shared_flags |= USB_ADDRESS_SET;
                controller.profile_dirty = 0;
            }
            break;
        case FEATURE_MODE: {
            uint8_t mode = report[1];
            uint32_t flags = *shared_flags;
            *shared_flags = mode == 11 ? flags & ~USB_FEATURE_ENABLED : flags | USB_FEATURE_ENABLED;
            break;
        }
        case FEATURE_PAIR:
            for (unsigned i = 0; i < sizeof controller.peer_address; i++)
                controller.peer_address[5 - i] = report[1 + i];
            for (unsigned i = 0; i < sizeof controller.link_key; ++i)
                controller.link_key[i] = report[7 + i];
            controller.saved_options[0] = 0x55;
            break;
    }
    return 0;
}
