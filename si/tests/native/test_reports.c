/* What a USB host makes of the descriptors: the items of the report
 * descriptors and the lengths and endpoint counts of the interfaces. */
#include "base/hid_items.h"
#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/usb/reports.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { REPORT_IDS = 256, SWITCH_REPORT_BYTES = 63 };
enum { DESCRIPTOR_INTERFACE = 4, DESCRIPTOR_ENDPOINT = 5, DIRECTION_IN = 0x80 };

typedef struct {
    unsigned input[REPORT_IDS], output[REPORT_IDS];
} ReportBits;

/* Short items of HID 1.11, 6.2.2.2, by tag and type. */
enum {
    ITEM_INPUT = 0x80,
    ITEM_OUTPUT = 0x90,
    ITEM_COLLECTION = 0xa0,
    ITEM_END_COLLECTION = 0xc0,
    ITEM_REPORT_SIZE = 0x74,
    ITEM_REPORT_ID = 0x84,
    ITEM_REPORT_COUNT = 0x94,
    ITEM_MASK = 0xfc,
    ITEM_SIZE_MASK = 3
};

static ReportBits parse(const uint8_t *data, unsigned size)
{
    ReportBits bits = {0};
    unsigned width = 0, count = 0, id = 0, depth = 0;
    for (unsigned at = 0; at < size;) {
        uint8_t item = data[at++];
        unsigned length = item & ITEM_SIZE_MASK, value = 0;
        if (length == ITEM_SIZE_MASK)
            length = 4;
        assert(at + length <= size);
        for (unsigned i = 0; i < length; ++i)
            value |= (unsigned)data[at++] << (8 * i);
        switch (item & ITEM_MASK) {
            case ITEM_REPORT_SIZE:
                width = value;
                break;
            case ITEM_REPORT_COUNT:
                count = value;
                break;
            case ITEM_REPORT_ID:
                assert(value > 0 && value < REPORT_IDS);
                id = value;
                break;
            case ITEM_INPUT:
                assert(depth);
                bits.input[id] += width * count;
                break;
            case ITEM_OUTPUT:
                assert(depth);
                bits.output[id] += width * count;
                break;
            case ITEM_COLLECTION:
                ++depth;
                break;
            case ITEM_END_COLLECTION:
                assert(depth-- > 0);
                break;
            default:
                break;
        }
    }
    assert(depth == 0);
    return bits;
}

static void check_switch(void)
{
    static const uint8_t inputs[] = {0x30, 0x21, 0x81}, outputs[] = {0x01, 0x10, 0x80, 0x82};
    ReportBits bits = parse(switch_report_descriptor, sizeof switch_report_descriptor);
    unsigned total = 0, expected = 0;
    for (unsigned i = 0; i < sizeof inputs; ++i)
        expected += bits.input[inputs[i]] == 8 * SWITCH_REPORT_BYTES;
    for (unsigned i = 0; i < sizeof outputs; ++i)
        expected += bits.output[outputs[i]] == 8 * SWITCH_REPORT_BYTES;
    for (unsigned id = 0; id < REPORT_IDS; ++id)
        total += !!bits.input[id] + !!bits.output[id];
    /* Every report fills a packet with its ID, and there is no other. */
    assert(expected == sizeof inputs + sizeof outputs && total == expected);
}

static void check_xinput(void)
{
    ReportBits bits = parse(xinput_report_descriptor, sizeof xinput_report_descriptor);
    assert(bits.input[0] && bits.input[0] % 8 == 0);
    assert(bits.input[0] / 8 <= sizeof(XInputReport));
}

static void check_interfaces(const uint8_t *data, unsigned size, unsigned interfaces)
{
    unsigned found = 0, endpoints = 0;
    bool used[2][16] = {{false}};
    for (unsigned at = 0; at < size; at += data[at]) {
        assert(data[at] >= 2 && at + data[at] <= size);
        const uint8_t *item = data + at;
        if (item[1] == DESCRIPTOR_INTERFACE) {
            assert(endpoints == 0 && item[2] == found++);
            endpoints = item[4];
        } else if (item[1] == DESCRIPTOR_ENDPOINT) {
            assert(endpoints-- > 0);
            bool *slot = &used[!!(item[2] & DIRECTION_IN)][item[2] & 15];
            assert(!*slot);
            *slot = true;
        }
    }
    assert(endpoints == 0 && found == interfaces);
}

static void check_compatible_id(void)
{
    /* Windows takes its Xbox 360 driver by this record. */
    assert(xinput_compatible_id[0] == sizeof xinput_compatible_id);
    assert(!memcmp(xinput_compatible_id + 18, "XUSB10\0", 8));
}

int main(void)
{
    check_switch();
    check_xinput();
    check_interfaces(hid_interface, sizeof hid_interface, 1);
    check_interfaces(xinput_interfaces, sizeof xinput_interfaces, 4);
    check_compatible_id();
    puts("USB reports, interfaces and the compatible ID passed");
}
