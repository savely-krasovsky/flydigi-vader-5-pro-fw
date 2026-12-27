#include "bluetooth/att_packet.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/ram.h"
#include "reconstruction/catalog.h"
#include "system/task.h"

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
const uint8_t serial_service[] = {SERIAL_UUID(1)};
_Static_assert(sizeof serial_service == sizeof catalog.serial_service, "serial service UUID");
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

_Static_assert(sizeof touch_values == ATT_TEMPLATE_CAPACITY &&
                   sizeof image_values == ATT_TEMPLATE_CAPACITY &&
                   sizeof gamepad_values == ATT_TEMPLATE_CAPACITY,
               "Maximum ATT characteristic lists");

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

static bool descriptor_list(const AttQuery *query, AclReplies *reply)
{
    unsigned start = controller.le_request.start;
    unsigned end = controller.le_request.end;
    if (start == 10 && end == 11) {
        ATT_SEND_REPLY(reply->standard, catalog.service_descriptors, query->bearer);
    } else if (start == 37 && end == 37) {
        att_descriptor(37, 0x2901);
    } else if (start == 40 && end == 41) {
        ATT_SEND_REPLY(reply->standard, catalog.serial_descriptors, query->bearer);
    } else if (start == 28 && end == 28) {
        att_descriptor(28, 0x2908);
    } else if (start == 45 && end == 46) {
        ATT_SEND_REPLY(reply->standard, catalog.profile_descriptors, query->bearer);
    } else if (start == 50 && end == 50) {
        att_descriptor(50, CLIENT_CONFIGURATION);
    } else if (start == 44 && end == 44) {
        att_descriptor(44, CLIENT_CONFIGURATION);
    } else if (start == 24 && end == 25) {
        ATT_SEND_REPLY(reply->standard, catalog.input_descriptors, query->bearer);
    } else if (start == 36 && end == 36) {
        att_descriptor(36, 0x2907);
    } else if (start == 25 && end == 25) {
        att_descriptor(25, CLIENT_CONFIGURATION);
    } else if (start == 32 && end == 33) {
        ATT_SEND_REPLY(reply->standard, catalog.second_contact_descriptors, query->bearer);
    } else if (start == 28 && end == 29) {
        ATT_SEND_REPLY(reply->standard, catalog.output_descriptors, query->bearer);
    } else if (start == 19 && end == 20) {
        ATT_SEND_REPLY(reply->standard, catalog.gamepad_descriptors, query->bearer);
    } else if (start == 48 && end == 49) {
        ATT_SEND_REPLY(reply->standard, catalog.block_descriptors, query->bearer);
    } else if (start == 44 && end == 45) {
        ATT_SEND_REPLY(reply->standard, catalog.identify_descriptors, query->bearer);
    } else if (start == 39 && end == 40) {
        ATT_SEND_REPLY(reply->standard, catalog.uart_descriptors, query->bearer);
    } else if (start == 35 && end == 36) {
        ATT_SEND_REPLY(reply->standard, catalog.third_contact_descriptors, query->bearer);
    } else if (start == 31 && end == 32) {
        ATT_SEND_REPLY(reply->standard, catalog.first_contact_descriptors, query->bearer);
    } else if (start == 21 && end == 21) {
        ATT_SEND_REPLY(reply->standard, catalog.gamepad_configuration, query->bearer);
    } else {
        return false;
    }
    return true;
}

static bool characteristic_list(AttBearer bearer, AclReplies *reply, unsigned start, unsigned end)
{
    if (start == 1 && end == 11) {
        ATT_SEND_REPLY(reply->standard, catalog.gap_values, bearer);
    } else if (start == 7 && end == 11) {
        ATT_SEND_REPLY(reply->standard, catalog.gatt_values, bearer);
    } else if (start == 1 && end == 7) {
        ATT_SEND_REPLY(reply->standard, catalog.gap_values, bearer);
    } else if (start == 8 && end == 11) {
        ATT_SEND_REPLY(reply->standard, catalog.gatt_values, bearer);
    } else if (start == 12 && end == 16) {
        ATT_SEND_REPLY(reply->declarations, catalog.version_values, bearer);
    } else if (start == 17 && end == 33) {
        ATT_SEND_REPLY(reply->declarations, catalog.input_values, bearer);
    } else if (start == 23 && end == 33) {
        ATT_SEND_REPLY(reply->declarations, catalog.output_values, bearer);
    } else if (start == 34 && end == 41) {
        ATT_SEND_REPLY(reply->standard, catalog.uart_rx, bearer);
    } else if (start == 36 && end == 41) {
        ATT_SEND_REPLY(reply->standard, catalog.uart_tx, bearer);
    } else if (start == 42 && end == 46) {
        ATT_SEND_REPLY(reply->standard, catalog.profile_value, bearer);
    } else if (start == 47 && end == 50) {
        ATT_SEND_REPLY(reply->standard, catalog.battery_value, bearer);
    } else if (start == 22 && end == 40) {
        ATT_SEND_REPLY(reply->standard, catalog.touch_values, bearer);
    } else if (start == 41 && end == 49) {
        ATT_SEND_REPLY(reply->standard, catalog.image_values, bearer);
    } else if (start == 16 && end == 21) {
        ATT_SEND_REPLY(reply->standard, catalog.gamepad_values, bearer);
    } else if (start == 9 && end == 15) {
        ATT_SEND_REPLY(reply->standard, catalog.device_values, bearer);
    } else {
        return false;
    }
    return true;
}

static void find_information(const AttQuery *query, AclReplies *reply)
{
    if (controller.flashplay.pair != LE_SERIAL_PROFILE && descriptor_list(query, reply))
        return;
    if (query->start == 11 || query->start == 15)
        att_descriptors(query->start);
    else
        att_error(query->start, ATT_FIND_INFORMATION, NOT_FOUND);
}

static void find_by_type(const AttQuery *query, AclReplies *reply)
{
    if (controller.flashplay.pair != LE_HID_PROFILE || query->type != PRIMARY)
        return;
    if (controller.le_request.start != 1 || controller.le_request.end != LAST_HANDLE) {
        ATT_LOAD_REPLY(reply->standard, catalog.service_missing, query->bearer);
        reply->standard[ATT_VALUE + 1] = 12;
        reply->standard[ATT_VALUE + 2] = 0;
        hci_send_acl(reply->standard + 1, sizeof catalog.service_missing - 1);
        return;
    }
    uint8_t low = query->pdu[7], high = query->pdu[8];
    if (low == (uint8_t)GAP && high == GAP >> 8)
        ATT_SEND_REPLY(reply->standard, catalog.found_gap, query->bearer);
    else if (low == (uint8_t)GATT && high == GATT >> 8)
        ATT_SEND_REPLY(reply->standard, catalog.found_gatt, query->bearer);
    else
        ATT_SEND_REPLY(reply->standard, catalog.service_missing, query->bearer);
}

static void read_type(const AttQuery *query, AclReplies *reply)
{
    unsigned start = query->start;
    const LeRequest *range = &controller.le_request;
    switch (query->type) {
        case INCLUDE:
            if (controller.flashplay.pair != LE_SERIAL_PROFILE && range->start == 15 &&
                range->end == 40) {
                ATT_SEND_REPLY(reply->standard, catalog.battery_include, query->bearer);
                return;
            }
            break;
        case GATT_DECLARATION:
            if (controller.flashplay.pair == LE_SERIAL_PROFILE) {
                if (start == 8) {
                    ATT_SEND_REPLY(reply->standard, catalog.gatt_values, query->bearer);
                    return;
                }
                if (start == 12 || start == 14 || start == 15) {
                    att_serial_characteristic(start);
                    return;
                }
            } else if (controller.flashplay.pair == LE_HID_PROFILE) {
                /* Unlike Find Information, a failed HID characteristic search
                 * also reports the start from the shared request. */
                start = range->start;
                unsigned end = range->end;
                if (characteristic_list(query->bearer, reply, start, end))
                    return;
            } else {
                return;
            }
            break;
        case DEVICE_NAME:
            if (start == 8)
                return;
            if (start == 1) {
                ATT_SEND_REPLY(reply->standard, catalog.device_name, query->bearer);
                return;
            }
            break;
        case PNP_ID:
            if (controller.flashplay.pair != LE_SERIAL_PROFILE && range->start == 1 &&
                range->end == LAST_HANDLE) {
                ATT_SEND_REPLY(reply->standard, catalog.product_id, query->bearer);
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

static void read_groups(const AttQuery *query, AclReplies *reply)
{
    if (controller.flashplay.pair == LE_SERIAL_PROFILE) {
        if (query->type == PRIMARY) {
            if (query->start == 1)
                ATT_SEND_REPLY(reply->standard, catalog.serial_groups, query->bearer);
            else if (query->start == 12) {
                ATT_LOAD_REPLY(reply->standard, catalog.serial_group, query->bearer);
                enum { UUID_OFFSET = sizeof catalog.serial_group - sizeof catalog.serial_service };
                for (unsigned i = 0; i < sizeof catalog.serial_service; i++)
                    reply->standard[UUID_OFFSET + i] = catalog.serial_service[i];
                hci_send_acl(reply->standard + 1, sizeof catalog.serial_group - 1);
            }
        }
        return;
    }
    if (controller.flashplay.pair != LE_HID_PROFILE)
        return;
    const LeRequest *range = &controller.le_request;
    if (query->type == SECONDARY) {
        if (range->start == 1 && range->end == LAST_HANDLE) {
            att_services();
            return;
        }
    } else if (query->type == PRIMARY) {
        unsigned start = range->start;
        unsigned end = range->end;
        if (start == 1 && end == LAST_HANDLE) {
            att_services();
            att_update_parameters();
            return;
        }
        if (end == LAST_HANDLE) {
            switch (start) {
                case 17:
                    ATT_SEND_REPLY(reply->standard, catalog.hid_group, query->bearer);
                    return;
                case 22:
                    ATT_SEND_REPLY(reply->standard, catalog.touch_group, query->bearer);
                    return;
                case 34:
                    ATT_SEND_REPLY(reply->standard, catalog.uart_group, query->bearer);
                    return;
                case 41:
                    ATT_SEND_REPLY(reply->standard, catalog.image_group, query->bearer);
                    return;
                case 42:
                    ATT_SEND_REPLY(reply->standard, catalog.profile_group, query->bearer);
                    return;
                case 47:
                    ATT_SEND_REPLY(reply->standard, catalog.battery_group, query->bearer);
                    return;
            }
        }
    } else {
        return;
    }
    att_error(query->start, ATT_READ_GROUP, NOT_FOUND);
}

void att_discover(const AttQuery *query, AclReplies *reply)
{
    switch (query->opcode) {
        case ATT_EXCHANGE_MTU:
            att_mtu(controller.flashplay.pair == LE_SERIAL_PROFILE ? 133 : 23);
            break;
        case ATT_FIND_INFORMATION:
            find_information(query, reply);
            break;
        case ATT_FIND_BY_TYPE:
            find_by_type(query, reply);
            break;
        case ATT_READ_BY_TYPE:
            read_type(query, reply);
            break;
        case ATT_READ_GROUP:
            read_groups(query, reply);
            break;
    }
}
