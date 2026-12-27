#include "bluetooth/att_packet.h"
#include "bluetooth/bytes.h"
#include "reconstruction/ram.h"
#include "system/task.h"
#include <string.h>

enum {
    PRIMARY = 0x2800,
    SECONDARY,
    INCLUDE,
    DEVICE_NAME = 0x2a00,
    PNP_ID = 0x2a50,
    SERVER_FEATURES = 0x2b3a,
    GAP = 0x1800,
    GATT = 0x1801,
    BATTERY = 0x180f,
    HID = 0x1812,
    NOT_FOUND = 10,
    LAST_HANDLE = 0xffff
};

#define GROUP(first, last, uuid) WORD(first), WORD(last), WORD(uuid)
#define CHARACTERISTIC(handle, properties, uuid)                                                   \
    WORD(handle), properties, WORD((handle) + 1), WORD(uuid)
#define DESCRIPTOR(handle, uuid) WORD(handle), WORD(uuid)
#define IMAGE_UUID(id)           0, 0, 0, 0, 0, 0, 0, 0xb0, 0, 0x40, 0x51, 4, id, 0xff, 0, 0xf0
#define GAMEPAD_UUID(id)                                                                           \
    0xab, 0x89, 0x67, 0x45, 0x23, 1, 0x88, 0x88, 0x66, 0x66, 0x11, 0x11, id, 0, 0x68, 0x91
#define PROFILE_UUID(id) 0x12, id, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0

// clang-format off
ATT_REPLY(found_gatt, ATT_FIND_BY_TYPE_REPLY, WORD(8), WORD(11));
ATT_REPLY(found_gap, ATT_FIND_BY_TYPE_REPLY, WORD(1), WORD(7));
ATT_REPLY(service_missing, ATT_ERROR, ATT_FIND_BY_TYPE, WORD(50), NOT_FOUND);
ATT_REPLY(serial_groups, ATT_READ_GROUP_REPLY, 6, GROUP(1, 7, GAP), GROUP(8, 11, GATT));
ATT_REPLY(hid_group, ATT_READ_GROUP_REPLY, 6, GROUP(17, 33, HID));
ATT_REPLY(touch_group, ATT_READ_GROUP_REPLY, 6, GROUP(22, 40, HID));
ATT_REPLY(battery_group, ATT_READ_GROUP_REPLY, 6, GROUP(47, 50, BATTERY));
ATT_REPLY(uart_group, ATT_READ_GROUP_REPLY, 20, WORD(34), WORD(41), SERIAL_UUID(1));
ATT_REPLY(profile_group, ATT_READ_GROUP_REPLY, 20, WORD(42), WORD(46), PROFILE_UUID(0x19));
ATT_REPLY(image_group, ATT_READ_GROUP_REPLY, 20, WORD(41), WORD(49), IMAGE_UUID(0xc0));
static const uint8_t serial_service[] = {SERIAL_UUID(1)};
ATT_REPLY(serial_group, ATT_READ_GROUP_REPLY, 20, WORD(12), WORD(LAST_HANDLE), SERIAL_UUID(1));

ATT_REPLY(battery_include, ATT_READ_BY_TYPE_REPLY, 8, WORD(16), GROUP(41, 44, BATTERY));
ATT_REPLY(product_id, ATT_READ_BY_TYPE_REPLY, 9, WORD(16), 1, WORD(0xd7d7), WORD(0x41), WORD(0x101));
ATT_REPLY(device_name, ATT_READ_BY_TYPE_REPLY, 21, WORD(3),
          'F','l','y','d','i','g','i',' ','V','a','d','e','r',' ','5',' ','P','r','o');
ATT_REPLY(gap_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(2, 10, DEVICE_NAME),
          CHARACTERISTIC(4, 2, 0x2a01), CHARACTERISTIC(6, 2, 0x2a04));
ATT_REPLY(gatt_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(9, 0x20, 0x2a05));
ATT_REPLY(device_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(10, 2, 0x2a29),
          CHARACTERISTIC(12, 2, 0x2a26), CHARACTERISTIC(14, 2, PNP_ID));
ATT_REPLY(version_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(13, 2, 0x2a26),
          CHARACTERISTIC(15, 2, PNP_ID));
ATT_REPLY(input_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(18, 2, 0x2a4a),
          CHARACTERISTIC(20, 2, 0x2a4b), CHARACTERISTIC(22, 0x12, 0x2a4d));
ATT_REPLY(output_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(26, 14, 0x2a4d),
          CHARACTERISTIC(30, 4, 0x2a4c), CHARACTERISTIC(32, 6, 0x2a4e));
ATT_REPLY(touch_values, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(23, 2, 0x2a4a),
          CHARACTERISTIC(25, 4, 0x2a4c), CHARACTERISTIC(27, 2, 0x2a4b),
          CHARACTERISTIC(29, 0x1a, 0x2a4d), CHARACTERISTIC(33, 0x1a, 0x2a4d),
          CHARACTERISTIC(37, 0x1a, 0x2a4d));
ATT_REPLY(battery_value, ATT_READ_BY_TYPE_REPLY, 7, CHARACTERISTIC(48, 0x12, 0x2a19));
ATT_REPLY(uart_rx, ATT_READ_BY_TYPE_REPLY, 21, WORD(35), 8, WORD(36), SERIAL_UUID(2));
ATT_REPLY(uart_tx, ATT_READ_BY_TYPE_REPLY, 21, WORD(38), 16, WORD(39), SERIAL_UUID(3));
ATT_REPLY(profile_value, ATT_READ_BY_TYPE_REPLY, 21, WORD(43), 0x16, WORD(44), PROFILE_UUID(0x2b));
ATT_REPLY(image_values, ATT_READ_BY_TYPE_REPLY, 21, WORD(42), 0x1c, WORD(43), IMAGE_UUID(0xc1),
          WORD(46), 0x1c, WORD(47), IMAGE_UUID(0xc2));
ATT_REPLY(gamepad_values, ATT_READ_BY_TYPE_REPLY, 21, WORD(17), 4, WORD(18), GAMEPAD_UUID(2),
          WORD(19), 0x12, WORD(20), GAMEPAD_UUID(3));

#define PAIR(name, first, uuid1, uuid2) ATT_REPLY(name, ATT_FIND_INFORMATION_REPLY, 1, \
                     DESCRIPTOR(first, uuid1), DESCRIPTOR((first)+1, uuid2))
ATT_REPLY(gamepad_configuration, ATT_FIND_INFORMATION_REPLY, 1, DESCRIPTOR(21, CLIENT_CONFIGURATION));
PAIR(service_descriptors, 10, 0x0a05, CLIENT_CONFIGURATION);
PAIR(gamepad_descriptors, 19, CLIENT_CONFIGURATION, 0x2908);
PAIR(input_descriptors, 24, CLIENT_CONFIGURATION, 0x2908);
PAIR(output_descriptors, 28, CLIENT_CONFIGURATION, 0x2908);
PAIR(first_contact_descriptors, 31, CLIENT_CONFIGURATION, 0x2908);
PAIR(second_contact_descriptors, 32, CLIENT_CONFIGURATION, 0x2908);
PAIR(third_contact_descriptors, 35, CLIENT_CONFIGURATION, 0x2908);
PAIR(uart_descriptors, 39, CLIENT_CONFIGURATION, 0x2908);
PAIR(serial_descriptors, 40, 0x2901, CLIENT_CONFIGURATION);
PAIR(identify_descriptors, 44, CLIENT_CONFIGURATION, 0x2901);
PAIR(profile_descriptors, 45, CLIENT_CONFIGURATION, 0x2901);
PAIR(block_descriptors, 48, CLIENT_CONFIGURATION, 0x2901);
// clang-format on

typedef struct {
    uint16_t start, end;
    const uint8_t *packet;
} AttributeRange;

static const AttributeRange descriptors[] = {
    {10, 11, service_descriptors},        {19, 20, gamepad_descriptors},
    {21, 21, gamepad_configuration},      {24, 25, input_descriptors},
    {28, 29, output_descriptors},         {31, 32, first_contact_descriptors},
    {32, 33, second_contact_descriptors}, {35, 36, third_contact_descriptors},
    {39, 40, uart_descriptors},           {40, 41, serial_descriptors},
    {44, 45, identify_descriptors},       {45, 46, profile_descriptors},
    {48, 49, block_descriptors}};

static const AttributeRange characteristics[] = {
    {1, 7, gap_values},       {1, 11, gap_values},     {7, 11, gatt_values},
    {8, 11, gatt_values},     {9, 15, device_values},  {12, 16, version_values},
    {16, 21, gamepad_values}, {17, 33, input_values},  {22, 40, touch_values},
    {23, 33, output_values},  {34, 41, uart_rx},       {36, 41, uart_tx},
    {41, 49, image_values},   {42, 46, profile_value}, {47, 50, battery_value}};

static int send_range(const AttributeRange *ranges, unsigned count)
{
    const LeRequest *request = &controller.le_request;
    for (unsigned i = 0; i < count; i++) {
        if (ranges[i].start == request->start && ranges[i].end == request->end) {
            att_send_template(ranges[i].packet);
            return 1;
        }
    }
    return 0;
}

static void find_information(unsigned start, unsigned end)
{
    if (controller.flashplay.pair != LE_SERIAL_PROFILE) {
        if (send_range(descriptors, sizeof descriptors / sizeof descriptors[0]))
            return;
        if (start == end) {
            switch (start) {
                case 25:
                case 44:
                case 50:
                    att_descriptor(start, CLIENT_CONFIGURATION);
                    return;
                case 28:
                    att_descriptor(start, 0x2908);
                    return;
                case 36:
                    att_descriptor(start, 0x2907);
                    return;
                case 37:
                    att_descriptor(start, 0x2901);
                    return;
            }
        }
    }
    if (start == 11 || start == 15)
        att_descriptors(start);
    else
        att_error(start, ATT_FIND_INFORMATION, NOT_FOUND);
}

static void find_by_type(unsigned start, unsigned end, unsigned type, unsigned value)
{
    if (controller.flashplay.pair != LE_HID_PROFILE || type != PRIMARY)
        return;
    if (start != 1 || end != LAST_HANDLE)
        att_error(12, ATT_FIND_BY_TYPE, NOT_FOUND);
    else if (value == GAP)
        att_send_template(found_gap);
    else if (value == GATT)
        att_send_template(found_gatt);
    else
        att_send_template(service_missing);
}

static void read_type(unsigned start, unsigned end, unsigned type)
{
    unsigned profile = controller.flashplay.pair;
    switch (type) {
        case INCLUDE:
            if (profile != LE_SERIAL_PROFILE && start == 15 && end == 40) {
                att_send_template(battery_include);
                return;
            }
            break;
        case GATT_DECLARATION:
            if (profile == LE_SERIAL_PROFILE) {
                if (start == 8) {
                    att_send_template(gatt_values);
                    return;
                }
                if (start == 12 || start == 14 || start == 15) {
                    att_serial_characteristic(start);
                    return;
                }
            } else if (profile != LE_HID_PROFILE ||
                       send_range(characteristics,
                                  sizeof characteristics / sizeof characteristics[0]))
                return;
            break;
        case DEVICE_NAME:
            if (start == 8)
                return;
            if (start == 1) {
                att_send_template(device_name);
                return;
            }
            break;
        case PNP_ID:
            if (profile != LE_SERIAL_PROFILE && start == 1 && end == LAST_HANDLE) {
                att_send_template(product_id);
                return;
            }
            break;
        case SERVER_FEATURES:
            break;
        default:
            att_error(start, ATT_READ_BY_TYPE, 0);
            return;
    }
    att_error(start, ATT_READ_BY_TYPE, NOT_FOUND);
}

void att_update_parameters(void)
{
    task_delay(1);
    le_request_parameters();
}

static void read_groups(unsigned start, unsigned end, unsigned type)
{
    if (controller.flashplay.pair == LE_SERIAL_PROFILE) {
        if (type == PRIMARY) {
            if (start == 1)
                att_send_template(serial_groups);
            else if (start == 12) {
                uint8_t group[sizeof serial_group];
                memcpy(group, serial_group, sizeof group);
                memcpy(group + sizeof group - sizeof serial_service, serial_service,
                       sizeof serial_service);
                att_send_template(group);
            }
        }
        return;
    }
    if (controller.flashplay.pair != LE_HID_PROFILE || (type != PRIMARY && type != SECONDARY))
        return;
    if (end == LAST_HANDLE) {
        if (start == 1) {
            att_services();
            if (type == PRIMARY)
                att_update_parameters();
            return;
        }
        if (type == PRIMARY) {
            switch (start) {
                case 17:
                    att_send_template(hid_group);
                    return;
                case 22:
                    att_send_template(touch_group);
                    return;
                case 34:
                    att_send_template(uart_group);
                    return;
                case 41:
                    att_send_template(image_group);
                    return;
                case 42:
                    att_send_template(profile_group);
                    return;
                case 47:
                    att_send_template(battery_group);
                    return;
            }
        }
    }
    att_error(start, ATT_READ_GROUP, NOT_FOUND);
}

void att_discover(const uint8_t *pdu)
{
    const LeRequest *request = &controller.le_request;
    switch (pdu[0]) {
        case ATT_EXCHANGE_MTU:
            att_mtu(controller.flashplay.pair == LE_SERIAL_PROFILE ? 133 : 23);
            break;
        case ATT_FIND_INFORMATION:
            find_information(request->start, request->end);
            break;
        case ATT_FIND_BY_TYPE:
            find_by_type(request->start, request->end, bt_load16(pdu + 5), bt_load16(pdu + 7));
            break;
        case ATT_READ_BY_TYPE:
            read_type(request->start, request->end, bt_load16(pdu + 5));
            break;
        case ATT_READ_GROUP:
            read_groups(request->start, request->end, bt_load16(pdu + 5));
            break;
    }
}
