#include "bluetooth/gatt.h"
#include "bluetooth/bytes.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/ram.h"
#include "reconstruction/catalog.h"
#include "system/task.h"

static bool descriptor_list(const AttQuery *query, AclPrimary *reply)
{
    unsigned start = controller.le_request.start;
    unsigned end = controller.le_request.end;
    if (start == 10 && end == SERVICE_CHANGED_CCCD) {
        ATT_SEND_REPLY(reply->standard, catalog.service_descriptors, query->bearer);
    } else if (start == 37 && end == 37) {
        att_descriptor(37, 0x2901);
    } else if (start == 40 && end == HID_UART_CCCD) {
        ATT_SEND_REPLY(reply->standard, catalog.serial_descriptors, query->bearer);
    } else if (start == 28 && end == 28) {
        att_descriptor(28, 0x2908);
    } else if (start == 45 && end == 46) {
        ATT_SEND_REPLY(reply->standard, catalog.profile_descriptors, query->bearer);
    } else if (start == HID_BATTERY_CCCD && end == HID_BATTERY_CCCD) {
        att_descriptor(HID_BATTERY_CCCD, CLIENT_CONFIGURATION);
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

static bool characteristic_list(AttBearer bearer, AclReplies *replies, unsigned start, unsigned end)
{
    AclPrimary *reply = replies->primary;
    if (start == 1 && end == 11) {
        ATT_SEND_REPLY(reply->standard, catalog.gap_values, bearer);
    } else if (start == 7 && end == 11) {
        ATT_SEND_REPLY(reply->standard, catalog.gatt_values, bearer);
    } else if (start == 1 && end == 7) {
        ATT_SEND_REPLY(reply->standard, catalog.gap_values, bearer);
    } else if (start == 8 && end == 11) {
        ATT_SEND_REPLY(reply->standard, catalog.gatt_values, bearer);
    } else if (start == 12 && end == 16) {
        ATT_SEND_REPLY(replies->secondary->declarations, catalog.version_values, bearer);
    } else if (start == 17 && end == 33) {
        ATT_SEND_REPLY(replies->secondary->declarations, catalog.input_values, bearer);
    } else if (start == 23 && end == 33) {
        ATT_SEND_REPLY(replies->secondary->declarations, catalog.output_values, bearer);
    } else if (start == 34 && end == HID_UART_CCCD) {
        ATT_SEND_REPLY(reply->standard, catalog.uart_rx, bearer);
    } else if (start == 36 && end == HID_UART_CCCD) {
        ATT_SEND_REPLY(reply->standard, catalog.uart_tx, bearer);
    } else if (start == 42 && end == 46) {
        ATT_SEND_REPLY(reply->standard, catalog.profile_value, bearer);
    } else if (start == 47 && end == HID_BATTERY_CCCD) {
        ATT_SEND_REPLY(reply->standard, catalog.battery_value, bearer);
    } else if (start == 22 && end == 40) {
        ATT_SEND_REPLY(reply->declarations, catalog.touch_values, bearer);
    } else if (start == 41 && end == 49) {
        ATT_SEND_REPLY(reply->declarations, catalog.image_values, bearer);
    } else if (start == 16 && end == 21) {
        ATT_SEND_REPLY(reply->declarations, catalog.gamepad_values, bearer);
    } else if (start == 9 && end == 15) {
        ATT_SEND_REPLY(reply->standard, catalog.device_values, bearer);
    } else {
        return false;
    }
    return true;
}

static void find_information(const AttQuery *query, AclPrimary *reply)
{
    if (controller.flashplay.pair != LE_SERIAL_PROFILE && descriptor_list(query, reply))
        return;
    switch (query->start) {
        case SERVICE_CHANGED_CCCD:
            att_descriptors(SERVICE_CHANGED_CCCD);
            break;
        case SERIAL_TX_CCCD:
            att_descriptors(SERIAL_TX_CCCD);
            break;
        default:
            att_error(query->start, ATT_FIND_INFORMATION, NOT_FOUND);
            break;
    }
}

static void find_by_type(const AttQuery *query, AclPrimary *reply)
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

static void read_type(const AttQuery *query, AclReplies *replies)
{
    AclPrimary *reply = replies->primary;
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
                if (characteristic_list(query->bearer, replies, start, end))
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

static void read_groups(const AttQuery *query, AclPrimary *reply)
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

void att_receive(const AttQuery *query, AclReplies *replies)
{
    uint8_t opcode = query->pdu[0];
    switch (opcode) {
        case ATT_WRITE:
        case ATT_WRITE_COMMAND: {
            AttWriteHeader *prefix = &replies->primary->request;
            prefix->opcode = opcode;
            __builtin_memcpy(prefix->handle, &query->start, sizeof prefix->handle);
            const uint8_t *value = query->pdu + sizeof *prefix;
            if (prefix->opcode == ATT_WRITE)
                att_write_request(bt_load16(prefix->handle), value, query->l2cap_length);
            else
                att_write_command(value, query->l2cap_length[0] - (int)sizeof *prefix,
                                  replies->primary->transfer.serial);
            break;
        }
        case ATT_READ:
            att_read(query->start, query->bearer, replies->primary);
            break;
        case ATT_READ_BLOB:
            att_read_blob(query->start);
            break;
        case ATT_EXCHANGE_MTU:
            att_mtu(controller.flashplay.pair == LE_SERIAL_PROFILE ? 133 : 23);
            break;
        case ATT_FIND_INFORMATION:
            find_information(query, replies->primary);
            break;
        case ATT_FIND_BY_TYPE:
            find_by_type(query, replies->primary);
            break;
        case ATT_READ_BY_TYPE:
            read_type(query, replies);
            break;
        case ATT_READ_GROUP:
            read_groups(query, replies->primary);
            break;
    }
}
