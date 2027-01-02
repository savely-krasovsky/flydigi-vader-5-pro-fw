#include "btstack/gatt.h"
#include "bt/gatt_database.h"
#include "btctrler/bytes.h"
#include "state/peers.h"
#include <stdbool.h>

#define CHARACTERISTIC(handle, properties, uuid)                                                   \
    WORD(handle), properties, WORD((handle) + 1), WORD(uuid)
#define IMAGE_UUID(id) 0, 0, 0, 0, 0, 0, 0, 0xb0, 0, 0x40, 0x51, 4, id, 0xff, 0, 0xf0
#define GAMEPAD_UUID(id)                                                                           \
    0xab, 0x89, 0x67, 0x45, 0x23, 1, 0x88, 0x88, 0x66, 0x66, 0x11, 0x11, id, 0, 0x68, 0x91
#define PROFILE_UUID(id) 0x12, id, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0

/* att_send_reply fills in the handle and channel of each template. */
// clang-format off
static ATT_REPLY(found_gatt, ATT_FIND_BY_TYPE_REPLY, WORD(8), WORD(11));
static ATT_REPLY(found_gap, ATT_FIND_BY_TYPE_REPLY, WORD(1), WORD(7));
static ATT_REPLY(service_missing, ATT_ERROR, ATT_FIND_BY_TYPE, WORD(50), NOT_FOUND);
static ATT_REPLY(service_range_missing, ATT_ERROR, ATT_FIND_BY_TYPE, WORD(12), NOT_FOUND);
static ATT_REPLY(serial_groups, ATT_READ_GROUP_REPLY, 6, GATT_GROUP(1, 7, GAP), GATT_GROUP(8, 11, GATT));
static ATT_REPLY(hid_group, ATT_READ_GROUP_REPLY, 6, GATT_GROUP(17, 33, HID));
static ATT_REPLY(touch_group, ATT_READ_GROUP_REPLY, 6, GATT_GROUP(22, 40, HID));
static ATT_REPLY(battery_group, ATT_READ_GROUP_REPLY, 6, GATT_GROUP(47, 50, BATTERY));
static ATT_REPLY(uart_group, ATT_READ_GROUP_REPLY, 20, WORD(34), WORD(41), SERIAL_UUID(1));
static ATT_REPLY(profile_group, ATT_READ_GROUP_REPLY, 20, WORD(42), WORD(46), PROFILE_UUID(0x19));
static ATT_REPLY(image_group, ATT_READ_GROUP_REPLY, 20, WORD(41), WORD(49), IMAGE_UUID(0xc0));
static ATT_REPLY(serial_group, ATT_READ_GROUP_REPLY, 20, WORD(12), WORD(LAST_HANDLE), SERIAL_UUID(1));

static ATT_REPLY(battery_include, ATT_READ_BY_TYPE_REPLY, 8, WORD(16), GATT_GROUP(41, 44, BATTERY));
static ATT_REPLY(product_id, ATT_READ_BY_TYPE_REPLY, 9, WORD(16), 1, WORD(0xd7d7), WORD(0x41), WORD(0x101));
static ATT_REPLY(device_name, ATT_READ_BY_TYPE_REPLY, 2 + GAMEPAD_NAME_BYTES, WORD(3), GAMEPAD_NAME);
static ATT_REPLY(gap_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(2, 10, DEVICE_NAME),
                 CHARACTERISTIC(4, 2, APPEARANCE), CHARACTERISTIC(6, 2, PREFERRED_PARAMETERS));
static ATT_REPLY(gatt_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(9, 0x20, SERVICE_CHANGED));
static ATT_REPLY(device_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(10, 2, MANUFACTURER_NAME),
                 CHARACTERISTIC(12, 2, FIRMWARE_REVISION), CHARACTERISTIC(14, 2, PNP_ID));
static ATT_REPLY(version_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(13, 2, FIRMWARE_REVISION),
                 CHARACTERISTIC(15, 2, PNP_ID));
static ATT_REPLY(input_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(18, 2, HID_INFORMATION),
                 CHARACTERISTIC(20, 2, REPORT_MAP), CHARACTERISTIC(22, 0x12, REPORT));
static ATT_REPLY(output_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(26, 14, REPORT),
                 CHARACTERISTIC(30, 4, HID_CONTROL_POINT), CHARACTERISTIC(32, 6, PROTOCOL_MODE));
static ATT_REPLY(touch_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(23, 2, HID_INFORMATION),
                 CHARACTERISTIC(25, 4, HID_CONTROL_POINT), CHARACTERISTIC(27, 2, REPORT_MAP),
                 CHARACTERISTIC(29, 0x1a, REPORT), CHARACTERISTIC(33, 0x1a, REPORT),
                 CHARACTERISTIC(37, 0x1a, REPORT));
static ATT_REPLY(battery_value, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(48, 0x12, BATTERY_LEVEL));
static ATT_REPLY(uart_rx, ATT_READ_BY_TYPE_REPLY, 21, WORD(35), 8, WORD(36), SERIAL_UUID(2));
static ATT_REPLY(uart_tx, ATT_READ_BY_TYPE_REPLY, 21, WORD(38), 16, WORD(39), SERIAL_UUID(3));
static ATT_REPLY(profile_value, ATT_READ_BY_TYPE_REPLY, 21, WORD(43), 0x16, WORD(44), PROFILE_UUID(0x2b));
static ATT_REPLY(image_values, ATT_READ_BY_TYPE_REPLY, 21, WORD(42), 0x1c, WORD(43), IMAGE_UUID(0xc1),
                 WORD(46), 0x1c, WORD(47), IMAGE_UUID(0xc2));
static ATT_REPLY(gamepad_values, ATT_READ_BY_TYPE_REPLY, 21, WORD(17), 4, WORD(18), GAMEPAD_UUID(2),
                 WORD(19), 0x12, WORD(20), GAMEPAD_UUID(3));

_Static_assert(sizeof touch_values == ATT_TEMPLATE_CAPACITY &&
                   sizeof image_values == ATT_TEMPLATE_CAPACITY &&
                   sizeof gamepad_values == ATT_TEMPLATE_CAPACITY,
               "Maximum ATT characteristic lists");

#define PAIR(name, first, uuid1, uuid2) \
    static ATT_REPLY(name, ATT_FIND_INFORMATION_REPLY, 1, \
                     GATT_DESCRIPTOR(first, uuid1), GATT_DESCRIPTOR((first) + 1, uuid2))
static ATT_REPLY(gamepad_configuration, ATT_FIND_INFORMATION_REPLY, 1,
                 GATT_DESCRIPTOR(21, CLIENT_CONFIGURATION));
PAIR(service_descriptors, 10, 0x0a05, CLIENT_CONFIGURATION);
PAIR(gamepad_descriptors, 19, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(input_descriptors, 24, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(output_descriptors, 28, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(first_contact_descriptors, 31, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(second_contact_descriptors, 32, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(third_contact_descriptors, 35, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(uart_descriptors, 39, CLIENT_CONFIGURATION, REPORT_REFERENCE);
PAIR(serial_descriptors, 40, USER_DESCRIPTION, CLIENT_CONFIGURATION);
PAIR(identify_descriptors, 44, CLIENT_CONFIGURATION, USER_DESCRIPTION);
PAIR(profile_descriptors, 45, CLIENT_CONFIGURATION, USER_DESCRIPTION);
PAIR(block_descriptors, 48, CLIENT_CONFIGURATION, USER_DESCRIPTION);
// clang-format on

/* The reply to a search in one exact range of handles. The peer is known to ask
 * for these ranges only. */
typedef struct {
    uint16_t start, end;
    const uint8_t *reply;
    uint8_t size;
} RangeReply;

#define RANGE(start, end, reply) {start, end, (reply), sizeof(reply)}
#define COUNT(table)             (sizeof(table) / sizeof *(table))

static bool send_range(const RangeReply *table, unsigned count, unsigned start, unsigned end,
                       uint8_t *buffer, AttBearer bearer)
{
    for (unsigned i = 0; i < count; ++i) {
        if (table[i].start == start && table[i].end == end) {
            att_send_reply(buffer, table[i].reply, table[i].size, bearer);
            return true;
        }
    }
    return false;
}

static const RangeReply descriptor_ranges[] = {
    RANGE(10, SERVICE_CHANGED_CCCD, service_descriptors),
    RANGE(19, 20, gamepad_descriptors),
    RANGE(21, 21, gamepad_configuration),
    RANGE(24, 25, input_descriptors),
    RANGE(28, 29, output_descriptors),
    RANGE(31, 32, first_contact_descriptors),
    RANGE(32, 33, second_contact_descriptors),
    RANGE(35, 36, third_contact_descriptors),
    RANGE(39, 40, uart_descriptors),
    RANGE(40, HID_UART_CCCD, serial_descriptors),
    RANGE(44, 45, identify_descriptors),
    RANGE(45, 46, profile_descriptors),
    RANGE(48, 49, block_descriptors),
};

static const struct {
    uint16_t handle, uuid;
} single_descriptors[] = {
    {25, CLIENT_CONFIGURATION},      {28, REPORT_REFERENCE},
    {36, EXTERNAL_REPORT_REFERENCE}, {37, USER_DESCRIPTION},
    {44, CLIENT_CONFIGURATION},      {HID_BATTERY_CCCD, CLIENT_CONFIGURATION},
};

static bool descriptor_list(const AttQuery *query, const LeRequest *range, uint8_t *buffer)
{
    unsigned start = range->start;
    unsigned end = range->end;
    if (send_range(descriptor_ranges, COUNT(descriptor_ranges), start, end, buffer, query->bearer))
        return true;
    if (start != end)
        return false;
    for (unsigned i = 0; i < COUNT(single_descriptors); ++i) {
        if (single_descriptors[i].handle == start) {
            att_descriptor(start, single_descriptors[i].uuid);
            return true;
        }
    }
    return false;
}

static const RangeReply characteristic_ranges[] = {
    RANGE(1, 7, gap_values),
    RANGE(1, 11, gap_values),
    RANGE(7, 11, gatt_values),
    RANGE(8, 11, gatt_values),
    RANGE(9, 15, device_values),
    RANGE(12, 16, version_values),
    RANGE(16, 21, gamepad_values),
    RANGE(17, 33, input_values),
    RANGE(22, 40, touch_values),
    RANGE(23, 33, output_values),
    RANGE(34, HID_UART_CCCD, uart_rx),
    RANGE(36, HID_UART_CCCD, uart_tx),
    RANGE(41, 49, image_values),
    RANGE(42, 46, profile_value),
    RANGE(47, HID_BATTERY_CCCD, battery_value),
};

/* Services after the first three, which att_services lists. */
static const RangeReply group_ranges[] = {
    RANGE(17, LAST_HANDLE, hid_group),     RANGE(22, LAST_HANDLE, touch_group),
    RANGE(34, LAST_HANDLE, uart_group),    RANGE(41, LAST_HANDLE, image_group),
    RANGE(42, LAST_HANDLE, profile_group), RANGE(47, LAST_HANDLE, battery_group),
};

static void send_reply(const AttQuery *query, uint8_t *buffer, const uint8_t *source, unsigned size)
{
    att_send_reply(buffer, source, size, query->bearer);
}

static void single_descriptor(unsigned start)
{
    if (start == SERIAL_TX_CCCD)
        att_descriptors(SERIAL_TX_CCCD);
    else if (start == SERVICE_CHANGED_CCCD)
        att_descriptors(SERVICE_CHANGED_CCCD);
    else
        att_error(start, ATT_FIND_INFORMATION, NOT_FOUND);
}

static void find_information(const AttQuery *query, const LeRequest *range, uint8_t *buffer)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        single_descriptor(bt_load16(query->start));
        return;
    }
    if (!descriptor_list(query, range, buffer))
        single_descriptor(bt_load16(query->start));
}

static void find_by_type(const AttQuery *query, const LeRequest *range, uint8_t *buffer)
{
    if (peers_state()->flashplay.pair != LE_HID_PROFILE || query->type != PRIMARY)
        return;
    if (range->start != 1 || range->end != LAST_HANDLE) {
        send_reply(query, buffer, service_range_missing, sizeof service_range_missing);
        return;
    }
    unsigned service = bt_load16(query->packet + RX_ATT_FIND_VALUE);
    if (service == GAP)
        send_reply(query, buffer, found_gap, sizeof found_gap);
    else if (service == GATT)
        send_reply(query, buffer, found_gatt, sizeof found_gatt);
    else
        send_reply(query, buffer, service_missing, sizeof service_missing);
}

static void read_type(const AttQuery *query, const LeRequest *range, uint8_t *buffer)
{
    unsigned start = bt_load16(query->start);
    switch (query->type) {
        default:
            att_error(start, ATT_READ_BY_TYPE, 0);
            return;
        case INCLUDE:
            if (peers_state()->flashplay.pair != LE_SERIAL_PROFILE && range->start == 15 &&
                range->end == 40) {
                send_reply(query, buffer, battery_include, sizeof battery_include);
                return;
            }
            break;
        case GATT_DECLARATION:
            if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
                if (start == 8) {
                    send_reply(query, buffer, gatt_values, sizeof gatt_values);
                    return;
                }
                if (start == SERIAL_SERVICE || start == 14 || start == SERIAL_TX_CCCD) {
                    att_serial_characteristic(start);
                    return;
                }
            } else if (peers_state()->flashplay.pair == LE_HID_PROFILE) {
                /* An error reports this start too. */
                start = range->start;
                unsigned end = range->end;
                if (send_range(characteristic_ranges, COUNT(characteristic_ranges), start, end,
                               buffer, query->bearer))
                    return;
            } else {
                return;
            }
            break;
        case DEVICE_NAME:
            if (start == 8)
                return;
            if (start == 1) {
                send_reply(query, buffer, device_name, sizeof device_name);
                return;
            }
            break;
        case PNP_ID:
            if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
                att_error(start, ATT_READ_BY_TYPE, NOT_FOUND);
                return;
            }
            if (range->start != 1 || range->end != LAST_HANDLE)
                break;
            send_reply(query, buffer, product_id, sizeof product_id);
            return;
        case SERVER_FEATURES:
            break;
    }
    att_error(start, ATT_READ_BY_TYPE, NOT_FOUND);
}

static void read_groups(const AttQuery *query, const LeRequest *range, uint8_t *buffer)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        if (query->type == PRIMARY) {
            if (bt_load16(query->start) == SERIAL_SERVICE)
                send_reply(query, buffer, serial_group, sizeof serial_group);
            else if (bt_load16(query->start) == 1)
                send_reply(query, buffer, serial_groups, sizeof serial_groups);
        }
        return;
    }
    if (peers_state()->flashplay.pair != LE_HID_PROFILE)
        return;
    if (query->type == PRIMARY) {
        unsigned start = range->start;
        unsigned end = range->end;
        if (start == 1 && end == LAST_HANDLE) {
            att_services();
            att_update_parameters();
            return;
        }
        if (send_range(group_ranges, COUNT(group_ranges), start, end, buffer, query->bearer))
            return;
    } else if (query->type == SECONDARY) {
        if (range->start == 1 && range->end == LAST_HANDLE) {
            att_services();
            return;
        }
    } else {
        return;
    }
    att_error(bt_load16(query->start), ATT_READ_GROUP, NOT_FOUND);
}

void gatt_discover(const AttQuery *query, const LeRequest *range, uint8_t *buffer)
{
    switch (query->opcode) {
        case ATT_EXCHANGE_MTU:
            att_mtu(peers_state()->flashplay.pair == LE_SERIAL_PROFILE ? SERIAL_MTU : DEFAULT_MTU);
            break;
        case ATT_FIND_INFORMATION:
            find_information(query, range, buffer);
            break;
        case ATT_FIND_BY_TYPE:
            find_by_type(query, range, buffer);
            break;
        case ATT_READ_BY_TYPE:
            read_type(query, range, buffer);
            break;
        case ATT_READ_GROUP:
            read_groups(query, range, buffer);
            break;
        default:
            break;
    }
}
