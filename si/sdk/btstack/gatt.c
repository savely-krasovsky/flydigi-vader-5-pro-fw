#include "include_lib/btstack/gatt.h"
#include "sdk/btstack/attributes.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/gatt_database.h"
#include "sdk/btstack/le_acl.h"
#include "sdk/btstack/le_session.h"
#include "kernel/task.h"
#include "system/peers.h"
#include <stdbool.h>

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

static bool descriptor_list(const AttQuery *query, AclPrimary *reply)
{
    unsigned start = le_session.request.start;
    unsigned end = le_session.request.end;
    if (send_range(descriptor_ranges, COUNT(descriptor_ranges), start, end, *reply->main,
                   query->bearer))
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

static void send_reply(const AttQuery *query, AclPrimary *reply, const uint8_t *source,
                       unsigned size)
{
    att_send_reply(*reply->main, source, size, query->bearer);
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

static unsigned query_start(const AttQuery *query)
{
    return query->start[0] | query->start[1] << 8;
}

static void find_information(const AttQuery *query, AclPrimary *reply)
{
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        single_descriptor(query_start(query));
        return;
    }
    if (!descriptor_list(query, reply))
        single_descriptor(query_start(query));
}

static void find_by_type(const AttQuery *query, AclPrimary *reply)
{
    if (peers_state()->flashplay.pair != LE_HID_PROFILE || query->type != PRIMARY)
        return;
    if (le_session.request.start != 1 || le_session.request.end != LAST_HANDLE) {
        send_reply(query, reply, service_range_missing, sizeof service_range_missing);
        return;
    }
    unsigned service = bt_load16(query->packet + RX_ATT_FIND_VALUE);
    if (service == GAP)
        send_reply(query, reply, found_gap, sizeof found_gap);
    else if (service == GATT)
        send_reply(query, reply, found_gatt, sizeof found_gatt);
    else
        send_reply(query, reply, service_missing, sizeof service_missing);
}

static void read_type(const AttQuery *query, AclPrimary *reply)
{
    unsigned start = query_start(query);
    const LeRequest *range = &le_session.request;
    switch (query->type) {
        default:
            att_error(start, ATT_READ_BY_TYPE, 0);
            return;
        case INCLUDE:
            if (peers_state()->flashplay.pair != LE_SERIAL_PROFILE && range->start == 15 &&
                range->end == 40) {
                send_reply(query, reply, battery_include, sizeof battery_include);
                return;
            }
            break;
        case GATT_DECLARATION:
            if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
                if (start == 8) {
                    send_reply(query, reply, gatt_values, sizeof gatt_values);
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
                               *reply->main, query->bearer))
                    return;
            } else {
                return;
            }
            break;
        case DEVICE_NAME:
            if (start == 8)
                return;
            if (start == 1) {
                send_reply(query, reply, device_name, sizeof device_name);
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
            send_reply(query, reply, product_id, sizeof product_id);
            return;
        case SERVER_FEATURES:
            break;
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
    if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
        if (query->type == PRIMARY) {
            if (query_start(query) == SERIAL_SERVICE)
                send_reply(query, reply, serial_group, sizeof serial_group);
            else if (query_start(query) == 1)
                send_reply(query, reply, serial_groups, sizeof serial_groups);
        }
        return;
    }
    if (peers_state()->flashplay.pair != LE_HID_PROFILE)
        return;
    const LeRequest *range = &le_session.request;
    if (query->type == PRIMARY) {
        unsigned start = range->start;
        unsigned end = range->end;
        if (start == 1 && end == LAST_HANDLE) {
            att_services();
            att_update_parameters();
            return;
        }
        if (send_range(group_ranges, COUNT(group_ranges), start, end, *reply->main, query->bearer))
            return;
    } else if (query->type == SECONDARY) {
        if (range->start == 1 && range->end == LAST_HANDLE) {
            att_services();
            return;
        }
    } else {
        return;
    }
    att_error(query_start(query), ATT_READ_GROUP, NOT_FOUND);
}

void att_receive(const AttQuery *query, AclReplies *replies)
{
    uint8_t opcode = query->opcode;
    switch (opcode) {
        case ATT_WRITE:
            att_write_request(query_start(query), query->packet);
            break;
        case ATT_WRITE_COMMAND:
            att_write_command(query->packet, att_write_length(query->packet), replies->primary);
            break;
        case ATT_READ:
            att_read(query_start(query), &query->bearer, replies->primary);
            break;
        case ATT_READ_BLOB:
            att_read_blob(query_start(query));
            break;
        case ATT_EXCHANGE_MTU:
            att_mtu(peers_state()->flashplay.pair == LE_SERIAL_PROFILE ? SERIAL_MTU : DEFAULT_MTU);
            break;
        case ATT_FIND_INFORMATION:
            find_information(query, replies->primary);
            break;
        case ATT_FIND_BY_TYPE:
            find_by_type(query, replies->primary);
            break;
        case ATT_READ_BY_TYPE:
            read_type(query, replies->primary);
            break;
        case ATT_READ_GROUP:
            read_groups(query, replies->primary);
            break;
        default:
            break;
    }
}
