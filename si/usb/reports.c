#include "usb/hid.h"
#include "reconstruction/ram.h"
#include "reconstruction/report_catalog.h"
#include "base/hid_items.h"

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

typedef struct {
    const uint8_t *data;
    unsigned size;
} Report;

static inline Report active_report(void)
{
    return controller.mode == MODE_XINPUT
               ? (Report){report_catalog.xinput_report_descriptor, sizeof xinput_report_descriptor}
               : (Report){report_catalog.switch_report_descriptor, sizeof switch_report_descriptor};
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
