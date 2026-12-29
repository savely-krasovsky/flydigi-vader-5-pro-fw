#include "include_lib/btstack/sdp_database.h"
#include "base/hid_items.h"
#include "apps/gamepad/state/mode_state.h"
#include <stddef.h>

enum {
    SWITCH_HID_SIZE = 382,
    SWITCH_PNP_SIZE = 143,
    XBOX_HID_SIZE = 570,
    XBOX_PNP_SIZE = 133,
};
typedef struct {
    uint8_t switch_records[SDP_SEQUENCE_HEADER + SWITCH_HID_SIZE + SWITCH_PNP_SIZE];
    uint8_t xbox_records[SDP_SEQUENCE_HEADER + XBOX_HID_SIZE + XBOX_PNP_SIZE];
} ClassicServices;

_Static_assert(offsetof(ClassicServices, xbox_records) == 528 && sizeof(ClassicServices) == 1234,
               "SDP records");

/* Data elements in the SDP service database use big endian lengths and
 * integers. Lengths include encoded children but exclude the header. */
#define SIZE(...)          sizeof((uint8_t[]){__VA_ARGS__})
#define BIG(x)             (((x) >> 8) & 0xff), ((x) & 0xff)
#define SEQUENCE(...)      0x35, SIZE(__VA_ARGS__), __VA_ARGS__
#define LONG_SEQUENCE(...) 0x36, BIG(SIZE(__VA_ARGS__)), __VA_ARGS__
#define TEXT(...)          0x25, SIZE(__VA_ARGS__), __VA_ARGS__
#define LONG_TEXT(...)     0x26, BIG(SIZE(__VA_ARGS__)), __VA_ARGS__
#define UUID(id)           0x19, BIG(id)
#define BYTE(x)            0x08, (x)
#define WORD(x)            0x09, BIG(x)
#define DWORD(x)           0x0a, BIG((x) >> 16), BIG(x)
#define BOOLEAN(x)         0x28, (x)

#define SERVICE(handle, uuid) WORD(0), DWORD(handle), WORD(1), SEQUENCE(UUID(uuid))
#define STATE(x)              WORD(2), DWORD(x)
#define PROTOCOL(psm, id)     SEQUENCE(SEQUENCE(UUID(0x100), WORD(psm)), SEQUENCE(UUID(id)))
#define BROWSE_GROUP          WORD(5), SEQUENCE(UUID(0x1002))
#define LANGUAGE              WORD(6), SEQUENCE(WORD(0x656e), WORD(106), WORD(0x100))
#define PROFILE(id, version)  WORD(9), SEQUENCE(SEQUENCE(UUID(id), WORD(version)))
#define HID_CHANNELS(version)                                                                      \
    WORD(4), PROTOCOL(17, 17), BROWSE_GROUP, LANGUAGE, PROFILE(0x1124, version), WORD(13),         \
        SEQUENCE(PROTOCOL(19, 17))
#define LANGUAGES WORD(0x207), SEQUENCE(SEQUENCE(WORD(0x409), WORD(0x100)))
#define DEVICE_ID(vid, pid, version)                                                               \
    WORD(0x200), WORD(0x103), WORD(0x201), WORD(vid), WORD(0x202), WORD(pid), WORD(0x203),         \
        WORD(version), WORD(0x204), BOOLEAN(1), WORD(0x205), WORD(2)

#define STANDARD(id) REPORT(id), USAGE(id), BITS(8, 48)
#define EXTENDED(id) REPORT(id), USAGE(id), 0x75, 8, 0x96, 0x69, 1, INPUT(VARIABLE)
#define HID_GAMEPAD  PAGE(DESKTOP), USAGE(GAMEPAD), COLLECTION(APPLICATION)

// clang-format off
#define SWITCH_REPORT \
    HID_GAMEPAD, 0x06, 1, 255, \
    STANDARD(0x21), INPUT(VARIABLE), STANDARD(0x30), INPUT(VARIABLE), \
    EXTENDED(0x31), EXTENDED(0x32), EXTENDED(0x33), \
    REPORT(0x3f), BUTTONS(1, 16), LOGICAL(0, 1), BITS(1, 16), INPUT(VARIABLE), \
    PAGE(DESKTOP), USAGE(HAT), LOGICAL(0, 7), BITS(4, 1), INPUT(VARIABLE | NULL_STATE), \
    PAGE(9), BITS(4, 1), INPUT(1), \
    PAGE(DESKTOP), USAGE(X), USAGE(Y), USAGE(RX), USAGE(RY), \
    0x16, 0, 0, 0x27, 255, 255, 0, 0, BITS(16, 4), INPUT(VARIABLE), \
    0x06, 1, 255, STANDARD(1), OUTPUT(VARIABLE), STANDARD(0x10), OUTPUT(VARIABLE), \
    STANDARD(0x11), OUTPUT(VARIABLE), STANDARD(0x12), OUTPUT(VARIABLE), END_COLLECTION

#define STICK(x, y) USAGE(POINTER), COLLECTION(PHYSICAL), USAGE(x), USAGE(y), \
    0x15, 0, 0x27, 255, 255, 0, 0, 0x95, 2, 0x75, 16, INPUT(VARIABLE), END_COLLECTION
#define PADDING(width) LOGICAL(0, 0), BITS(width, 1), INPUT(CONSTANT)
#define TRIGGER(axis) PAGE(DESKTOP), USAGE(axis), 0x15, 0, 0x26, 255, 3, 0x95, 1, \
    0x75, 10, INPUT(VARIABLE), PADDING(6)
#define OCTET 0x15, 0, 0x26, 255, 0, BITS(8, 1)
#define GAMEPAD_INPUT \
    REPORT(1), STICK(X, Y), STICK(RX, RY), TRIGGER(Z), TRIGGER(RZ), \
    PAGE(DESKTOP), USAGE(HAT), LOGICAL(1, 8), PHYSICAL_MAX(315), 0x66, 20, 0, \
    BITS(4, 1), INPUT(VARIABLE | NULL_STATE), \
    BITS(4, 1), LOGICAL(0, 0), 0x35, 0, 0x45, 0, 0x65, 0, INPUT(CONSTANT), \
    BUTTONS(1, 10), LOGICAL(0, 1), BITS(1, 10), INPUT(VARIABLE), PADDING(6)
#define SYSTEM_INPUT PAGE(DESKTOP), USAGE(0x80), REPORT(2), COLLECTION(PHYSICAL), \
    USAGE(0x85), LOGICAL(0, 1), 0x95, 1, 0x75, 1, INPUT(VARIABLE), PADDING(7), END_COLLECTION
#define FORCE_FEEDBACK \
    PAGE(15), USAGE(0x21), REPORT(3), COLLECTION(2), \
    USAGE(0x97), LOGICAL(0, 1), BITS(4, 1), OUTPUT(VARIABLE), \
    LOGICAL(0, 0), BITS(4, 1), OUTPUT(CONSTANT), \
    USAGE(0x70), LOGICAL(0, 100), BITS(8, 4), OUTPUT(VARIABLE), \
    USAGE(0x50), 0x66, 1, 0x10, 0x55, 14, OCTET, OUTPUT(VARIABLE), \
    USAGE(0xa7), OCTET, OUTPUT(VARIABLE), 0x65, 0, 0x55, 0, \
    USAGE(0x7c), OCTET, OUTPUT(VARIABLE), END_COLLECTION
#define BATTERY_INPUT REPORT(4), PAGE(6), USAGE(0x20), OCTET, INPUT(VARIABLE)
#define XBOX_REPORT HID_GAMEPAD, GAMEPAD_INPUT, SYSTEM_INPUT, FORCE_FEEDBACK, BATTERY_INPUT, END_COLLECTION

static const ClassicServices sdp_services = {
    .switch_records = {
        LONG_SEQUENCE(
            LONG_SEQUENCE(
                SERVICE(0x10000, 0x1124), HID_CHANNELS(0x101),
                WORD(0x100), TEXT('P','r','o',' ','C','o','n','t','r','o','l','l','e','r'),
                WORD(0x101), TEXT('G','a','m','e','p','a','d'),
                WORD(0x102), TEXT('N','i','n','t','e','n','d','o'),
                WORD(0x201), WORD(0x111), WORD(0x202), BYTE(8), WORD(0x203), BYTE(0x21),
                WORD(0x204), BOOLEAN(1), WORD(0x205), BOOLEAN(1),
                WORD(0x206), SEQUENCE(SEQUENCE(BYTE(0x22), TEXT(SWITCH_REPORT))),
                LANGUAGES, WORD(0x209), BOOLEAN(1), WORD(0x20a), BOOLEAN(1),
                WORD(0x20c), WORD(3200), WORD(0x20d), BOOLEAN(0), WORD(0x20e), BOOLEAN(0)),
            LONG_SEQUENCE(
                SERVICE(0x10001, 0x1200), WORD(4), PROTOCOL(1, 1), LANGUAGE, PROFILE(0x1200, 0x100),
                WORD(0x100), TEXT('W','i','r','e','l','e','s','s',' ','G','a','m','e','p','a','d',' ',
                                  'P','n','P',' ','S','e','r','v','e','r'),
                WORD(0x101), TEXT('G','a','m','e','p','a','d'),
                DEVICE_ID(0x057e, 0x2009, 1)))
    },
    /* The Xbox service encodes the terminating NUL in each text element. */
    .xbox_records = {
        LONG_SEQUENCE(
            LONG_SEQUENCE(
                SERVICE(0x10000, 0x1124), STATE(0x313), HID_CHANNELS(0x100),
                WORD(0x100), TEXT('X','b','o','x',' ','B','l','u','e','t','o','o','t','h',' ',
                                  'G','a','m','e','p','a','d',0),
                WORD(0x101), TEXT('G','a','m','e','p','a','d',0),
                WORD(0x102), TEXT('M','i','c','r','o','s','o','f','t',' ','C','o','r','p','o',
                                  'r','a','t','i','o','n',0),
                WORD(0x200), WORD(0x100), WORD(0x201), WORD(0x111),
                WORD(0x202), BYTE(0x40), WORD(0x203), BYTE(0x21),
                WORD(0x204), BOOLEAN(1), WORD(0x205), BOOLEAN(1),
                WORD(0x206), LONG_SEQUENCE(LONG_SEQUENCE(BYTE(0x22), LONG_TEXT(XBOX_REPORT))),
                LANGUAGES, WORD(0x208), BOOLEAN(0), WORD(0x209), BOOLEAN(1), WORD(0x20a), BOOLEAN(0),
                WORD(0x20b), WORD(0x100), WORD(0x20c), WORD(3200),
                WORD(0x20d), BOOLEAN(1), WORD(0x20e), BOOLEAN(0)),
            LONG_SEQUENCE(
                SERVICE(0x10001, 0x1200), STATE(0x305), WORD(4), PROTOCOL(1, 1),
                BROWSE_GROUP, LANGUAGE, PROFILE(0x1200, 0x100),
                WORD(0x100), TEXT(0), WORD(0x101), TEXT(0), WORD(0x102), TEXT(0),
                DEVICE_ID(0x045e, 0x02e0, 0x903)))
    },
};
// clang-format on

_Static_assert(SIZE(SWITCH_REPORT) == 170 && SIZE(XBOX_REPORT) == 306, "wireless reports");

const SdpRecords *sdp_database(void)
{
    static const SdpRecords xbox = {sdp_services.xbox_records, XBOX_HID_SIZE, XBOX_PNP_SIZE};
    static const SdpRecords console = {sdp_services.switch_records, SWITCH_HID_SIZE,
                                       SWITCH_PNP_SIZE};

    if (mode_state()->mode == MODE_BLUETOOTH)
        return &xbox;
    if (mode_state()->mode == MODE_SWITCH)
        return &console;
    return NULL;
}
