#include "usb/hid.h"
#include "reconstruction/ram.h"

/* USB HID short items. Keep the original item widths, including the extended
 * Generic Desktop usages and the two different angular units for the hats. */
#define PAGE(page)          0x05, (page)
#define USAGE(id)           0x09, (id)
#define DESKTOP_USAGE(id)   0x0b, (id), 0, 1, 0
#define COLLECTION(type)    0xa1, (type)
#define END_COLLECTION      0xc0
#define REPORT(id)          0x85, (id)
#define BITS(width, count)  0x75, (width), 0x95, (count)
#define LOGICAL(low, high)  0x15, (low), 0x25, (high)
#define PHYSICAL_MAX(value) 0x35, 0, 0x46, (value) & 255, (value) >> 8
#define BUTTONS(low, high)  PAGE(9), 0x19, (low), 0x29, (high)
#define INPUT(flags)        0x81, (flags)
#define OUTPUT(flags)       0x91, (flags)

enum {
    DESKTOP = 1,
    JOYSTICK = 4,
    GAMEPAD = 5,
    POINTER = 1,
    X = 0x30,
    Y,
    Z,
    RX,
    RY,
    RZ,
    HAT = 0x39
};
enum { PHYSICAL, APPLICATION };
enum { VARIABLE = 2, CONSTANT = 3, NULL_STATE = 0x40, VOLATILE = 0x80 };

#define ANALOG_AXES(count)                                                                         \
    0x15, 0, 0x26, 255, 255, PHYSICAL_MAX(65535), 0x95, (count), 0x75, 16, INPUT(VARIABLE)

// clang-format off
static const uint8_t xinput_report_descriptor[] = {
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

static const uint8_t switch_report_descriptor[] = {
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

unsigned hid_descriptor_length(unsigned interface)
{
    if (interface != 0 && interface != 3)
        return 0;
    return controller.mode == MODE_XINPUT ? sizeof(xinput_report_descriptor)
                                          : sizeof(switch_report_descriptor);
}

const uint8_t *hid_descriptor(unsigned interface)
{
    if (interface != 0 && interface != 3)
        return NULL;
    return controller.mode == MODE_XINPUT ? xinput_report_descriptor : switch_report_descriptor;
}
