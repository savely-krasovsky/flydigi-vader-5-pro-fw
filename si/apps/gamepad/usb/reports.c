#include "apps/gamepad/usb/reports.h"
#include "base/hid_items.h"
#include "usb/interface.h"

enum {
    XINPUT_VENDOR = 0xff,
    XINPUT_CLASS = 0x5d,
    XINPUT_CONTROL = 1,
    XINPUT_ACCESSORY = 2,
    XINPUT_AUDIO = 3,
    XINPUT_SECURITY = 0xfd
};

// clang-format off
const uint8_t hid_interface[] = {
    USB_INTERFACE(0, 2, 3, 0, 0, 0),
    9, USB_DESC_HID, 0x11, 1, 0, 1, USB_DESC_REPORT, 203, 0,
    USB_ENDPOINT(USB_IN | 1, USB_INTERRUPT, USB_PACKET_SIZE, 8),
    USB_ENDPOINT(2, USB_INTERRUPT, USB_PACKET_SIZE, 8)
};

const uint8_t xinput_interfaces[] = {
    USB_INTERFACE(0, 2, XINPUT_VENDOR, XINPUT_CLASS, XINPUT_CONTROL, 0),
    17, 0x21, 0x10, 1, 1, 0x25, 0x81, 20, 3, 3, 3, 4, 19, 2, 8, 3, 3,
    USB_ENDPOINT(USB_IN | 1, USB_INTERRUPT, 32, 1),
    USB_ENDPOINT(2, USB_INTERRUPT, 32, 8),
    USB_INTERFACE(1, 2, XINPUT_VENDOR, XINPUT_CLASS, XINPUT_AUDIO, 0),
    27, 0x21, 0, 1, 1, 1, 0x83, 64, 1, 4, 32, 22, 0x85, 0, 0, 0, 0, 0, 0,
    22, 5, 0, 0, 0, 0, 0, 0,
    USB_ENDPOINT(USB_IN | 3, USB_INTERRUPT, 32, 2),
    USB_ENDPOINT(4, USB_INTERRUPT, 32, 4),
    USB_INTERFACE(2, 1, XINPUT_VENDOR, XINPUT_CLASS, XINPUT_ACCESSORY, 0),
    9, 0x21, 0, 1, 1, 0x22, 0x86, 7, 0,
    USB_ENDPOINT(USB_IN | 6, USB_INTERRUPT, 32, 16),
    USB_INTERFACE(3, 0, XINPUT_VENDOR, XINPUT_SECURITY, 0x13, 4),
    6, 0x41, 0, 1, 1, 3
};
// clang-format on

#define ANALOG_AXES(count)                                                                         \
    0x15, 0, 0x26, 255, 255, PHYSICAL_MAX(65535), 0x95, (count), 0x75, 16, INPUT(VARIABLE)

// clang-format off
const uint8_t xinput_report_descriptor[] = {
    PAGE(DESKTOP), USAGE(GAMEPAD), COLLECTION(APPLICATION),
    COLLECTION(PHYSICAL), USAGE(X), USAGE(Y), ANALOG_AXES(2), END_COLLECTION,
    COLLECTION(PHYSICAL), USAGE(RX), USAGE(RY), ANALOG_AXES(2), END_COLLECTION,
    COLLECTION(PHYSICAL), USAGE(Z), ANALOG_AXES(1), END_COLLECTION,
    BUTTONS(1, 10), 0x95, 10, 0x75, 1, INPUT(VARIABLE),
    PAGE(DESKTOP), USAGE(HAT), LOGICAL(1, 8), PHYSICAL_MAX(4155), 0x66, 14, 0,
    BITS(4, 1), INPUT(VARIABLE | NULL_STATE),
    BITS(2, 1), INPUT(CONSTANT), BITS(8, 2), INPUT(CONSTANT), END_COLLECTION
};

#define VENDOR_REPORT(id, usage) REPORT(id), USAGE(usage), BITS(8, USB_PACKET_SIZE - 1)

const uint8_t switch_report_descriptor[] = {
    PAGE(DESKTOP), 0x15, 0, USAGE(JOYSTICK), COLLECTION(APPLICATION),
    REPORT(0x30), PAGE(DESKTOP),
    BUTTONS(1, 10), LOGICAL(0, 1), BITS(1, 10), 0x55, 0, 0x65, 0, INPUT(VARIABLE),
    BUTTONS(11, 14), LOGICAL(0, 1), BITS(1, 4), INPUT(VARIABLE), BITS(1, 2), INPUT(CONSTANT),
    DESKTOP_USAGE(POINTER), COLLECTION(PHYSICAL),
    DESKTOP_USAGE(X), DESKTOP_USAGE(Y), DESKTOP_USAGE(Z), DESKTOP_USAGE(RZ),
    0x15, 0, 0x27, 255, 255, 0, 0, BITS(16, 4), INPUT(VARIABLE), END_COLLECTION,
    DESKTOP_USAGE(HAT), LOGICAL(0, 7), PHYSICAL_MAX(315), 0x65, 20, BITS(4, 1), INPUT(VARIABLE),
    BUTTONS(15, 18), LOGICAL(0, 1), BITS(1, 4), INPUT(VARIABLE), BITS(8, 52), INPUT(CONSTANT),
    0x06, 0, 255, /* Vendor-defined page 0xff00 */
    VENDOR_REPORT(0x21, 1), INPUT(CONSTANT),
    VENDOR_REPORT(0x81, 2), INPUT(CONSTANT),
    VENDOR_REPORT(0x01, 3), OUTPUT(CONSTANT | VOLATILE),
    VENDOR_REPORT(0x10, 4), OUTPUT(CONSTANT | VOLATILE),
    VENDOR_REPORT(0x80, 5), OUTPUT(CONSTANT | VOLATILE),
    VENDOR_REPORT(0x82, 6), OUTPUT(CONSTANT | VOLATILE),
    END_COLLECTION
};

// clang-format on
_Static_assert(sizeof(xinput_report_descriptor) == 120 && sizeof(switch_report_descriptor) == 203,
               "USB report descriptors");

const uint8_t vibration_capabilities[] = {0, 8, 0, 255, 255, 0, 0, 0};
const uint8_t input_capabilities[] = {0,    20,  0xff, 0xf7, 255, 255, 0xc0, 255, 0xc0, 255,
                                      0xc0, 255, 0xc0, 255,  0,   0,   0,    0,   0,    0};
/* Microsoft OS 1.0 extended compatible ID, one interface, no sub-ID. */
const uint8_t xinput_compatible_id[40] = {[0] = 40, [5] = 1, [6] = 4, [8] = 1, [17] = 1, [18] = 'X',
                                          'U',      'S',     'B',     '1',     '0'};
const uint8_t hid_input_reply[] = {1, 1, 0, 1, 0, 0, 9, 0, 0xc0};
const uint8_t hid_feature_reply[USB_CONTROL_PACKET] = {
    0x21, 0x26, 2, 15,   0,    0,    0,    0,    0xc0, 0,    2,    0x15, 0,    0x26, 255,  0,
    9,    0xc5, 9, 0xc4, 0x95, 2,    0x75, 8,    0x81, 2,    5,    8,    9,    0x43, 0x15, 0,
    0x26, 255,  0, 0x35, 0,    0x46, 255,  0,    0x75, 8,    0x95, 1,    0x91, 0x82, 9,    0x44,
    0x91, 0x82, 9, 0x45, 0x91, 0x82, 9,    0x46, 0x91, 0x82, 5,    12,   9,    0,    0x15, 0x80};
