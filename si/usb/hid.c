#include "usb/hid.h"
#include "base/state.h"
#include "feedback/rumble.h"
#include "storage/router.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/peers.h"
#include "usb/reports.h"
#include "usb/usb_state.h"
#include <string.h>

MODULE_STATE struct {
    UsbDevice control;
    uint8_t saved_options[2];
} feature_state;

enum {
    OUTPUT_RUMBLE = 0x0201,
    FEATURE_PAIR = 0x0313,
    FEATURE_MODE = 0x03f4,
    FEATURE_ADDRESS = 0x03f5,
    USB_FEATURE_ENABLED = 1u << 11
};

void usb_control_read(uint8_t *destination, unsigned length)
{
    UsbEndpoints *endpoints = usb_state.endpoints[0];
    if (endpoints)
        memcpy(destination, endpoints->control, length);
}

/* The OUT callback receives one control packet after SET_REPORT. */
unsigned hid_set_report(UsbDevice *device, UsbRequest *request)
{
    uint8_t report[USB_CONTROL_PACKET];
    /* The application task also updates the flags consumed by this IRQ. */
    feature_state.control = *device;
    usb_control_read(report, request->length);
    switch (request->value) {
        case OUTPUT_RUMBLE:
            if (!report[0]) {
                rumble_set_motor(MOTOR_RIGHT, report[2] ? 255 : 0);
                rumble_set_motor(MOTOR_LEFT, report[4] < 64 ? 0 : report[4]);
            }
            break;
        case FEATURE_ADDRESS:
            peers_set_address(report + 2);
            if (peers_state()->address[0] == 0x55 && peers_state()->address[1] == 0xaa) {
                link_flags_set(USB_ADDRESS_SET);
                peers_set_dirty(0);
            }
            break;
        case FEATURE_MODE: {
            uint8_t mode = report[1];
            uint32_t flags = link_flags();
            link_flags_write(mode == 11 ? flags & ~USB_FEATURE_ENABLED
                                        : flags | USB_FEATURE_ENABLED);
            break;
        }
        case FEATURE_PAIR: {
            peers_set_reversed_address(report + 1);
            peers_set_link_key(report + 7);
            feature_state.saved_options[0] = 0x55;
            break;
        }
    }
    return 0;
}

void features_load(void)
{
    feature_state.saved_options[0] = 0;
    records_read(RECORD_INPUT_OPTIONS, feature_state.saved_options,
                 sizeof feature_state.saved_options);
}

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
