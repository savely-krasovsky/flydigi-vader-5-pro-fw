#include "bluetooth/gatt.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/attributes.h"
#include "bluetooth/gatt_database.h"
#include "bluetooth/le_acl.h"
#include "bluetooth/le_session.h"
#include "kernel/task.h"
#include "system/peers.h"
#include <stdbool.h>

static bool descriptor_list(const AttQuery *query, AclPrimary *reply)
{
    unsigned start = le_session.request.start;
    unsigned end = le_session.request.end;
    if (start == 10 && end == SERVICE_CHANGED_CCCD) {
        ATT_SEND_REPLY((*reply->main), service_descriptors, query->bearer);
    } else if (start == 37 && end == 37) {
        att_descriptor(37, 0x2901);
    } else if (start == 40 && end == HID_UART_CCCD) {
        ATT_SEND_REPLY((*reply->main), serial_descriptors, query->bearer);
    } else if (start == 28 && end == 28) {
        att_descriptor(28, 0x2908);
    } else if (start == 45 && end == 46) {
        ATT_SEND_REPLY((*reply->main), profile_descriptors, query->bearer);
    } else if (start == HID_BATTERY_CCCD && end == HID_BATTERY_CCCD) {
        att_descriptor(HID_BATTERY_CCCD, CLIENT_CONFIGURATION);
    } else if (start == 44 && end == 44) {
        att_descriptor(44, CLIENT_CONFIGURATION);
    } else if (start == 24 && end == 25) {
        ATT_SEND_REPLY((*reply->main), input_descriptors, query->bearer);
    } else if (start == 36 && end == 36) {
        att_descriptor(36, 0x2907);
    } else if (start == 25 && end == 25) {
        att_descriptor(25, CLIENT_CONFIGURATION);
    } else if (start == 32 && end == 33) {
        ATT_SEND_REPLY((*reply->main), second_contact_descriptors, query->bearer);
    } else if (start == 28 && end == 29) {
        ATT_SEND_REPLY((*reply->main), output_descriptors, query->bearer);
    } else if (start == 19 && end == 20) {
        ATT_SEND_REPLY((*reply->main), gamepad_descriptors, query->bearer);
    } else if (start == 48 && end == 49) {
        ATT_SEND_REPLY((*reply->main), block_descriptors, query->bearer);
    } else if (start == 44 && end == 45) {
        ATT_SEND_REPLY((*reply->main), identify_descriptors, query->bearer);
    } else if (start == 39 && end == 40) {
        ATT_SEND_REPLY((*reply->main), uart_descriptors, query->bearer);
    } else if (start == 35 && end == 36) {
        ATT_SEND_REPLY((*reply->main), third_contact_descriptors, query->bearer);
    } else if (start == 31 && end == 32) {
        ATT_SEND_REPLY((*reply->main), first_contact_descriptors, query->bearer);
    } else if (start == 21 && end == 21) {
        ATT_SEND_REPLY((*reply->main), gamepad_configuration, query->bearer);
    } else {
        return false;
    }
    return true;
}

static bool characteristic_list(AttBearer bearer, AclReplies *replies, unsigned start, unsigned end)
{
    AclPrimary *reply = replies->primary;
    /* These three characteristic lists share the same H4 size.
     * Only the device list comes from the primary reply slot. */
    uint8_t *response = NULL;
    if (start == 1 && end == 11) {
        ATT_SEND_REPLY((*reply->main), gap_values, bearer);
    } else if (start == 7 && end == 11) {
        ATT_SEND_REPLY((*reply->main), gatt_values, bearer);
    } else if (start == 1 && end == 7) {
        ATT_SEND_REPLY((*reply->main), gap_values, bearer);
    } else if (start == 8 && end == 11) {
        ATT_SEND_REPLY((*reply->main), gatt_values, bearer);
    } else if (start == 12 && end == 16) {
        ATT_SEND_REPLY(replies->secondary->declarations, version_values, bearer);
    } else if (start == 17 && end == 33) {
        ATT_LOAD_REPLY(replies->secondary->declarations, input_values, bearer);
        response = replies->secondary->declarations;
    } else if (start == 23 && end == 33) {
        ATT_LOAD_REPLY(replies->secondary->declarations, output_values, bearer);
        response = replies->secondary->declarations;
    } else if (start == 34 && end == HID_UART_CCCD) {
        ATT_SEND_REPLY((*reply->main), uart_rx, bearer);
    } else if (start == 36 && end == HID_UART_CCCD) {
        ATT_SEND_REPLY((*reply->main), uart_tx, bearer);
    } else if (start == 42 && end == 46) {
        ATT_SEND_REPLY((*reply->main), profile_value, bearer);
    } else if (start == 47 && end == HID_BATTERY_CCCD) {
        ATT_SEND_REPLY((*reply->main), battery_value, bearer);
    } else if (start == 22 && end == 40) {
        ATT_SEND_REPLY((*reply->main), touch_values, bearer);
    } else if (start == 41 && end == 49) {
        ATT_SEND_REPLY((*reply->main), image_values, bearer);
    } else if (start == 16 && end == 21) {
        ATT_SEND_REPLY((*reply->main), gamepad_values, bearer);
    } else if (start == 9 && end == 15) {
        ATT_LOAD_REPLY((*reply->main), device_values, bearer);
        response = (*reply->main);
    } else {
        return false;
    }
    if (response)
        hci_send_acl(response + 1, sizeof input_values - 1);
    return true;
}

/* The serial profile bypasses the HID descriptor ranges. Both paths
 * answer single-CCCD queries at the same two handles. */
static inline void single_descriptor(unsigned start)
{
    if (start == SERIAL_TX_CCCD)
        att_descriptors(SERIAL_TX_CCCD);
    else if (start == SERVICE_CHANGED_CCCD)
        att_descriptors(SERVICE_CHANGED_CCCD);
    else
        att_error(start, ATT_FIND_INFORMATION, NOT_FOUND);
}

/* Reconstruct the handle from the two saved bytes, since callbacks may
 * have changed the shared request by the time a reply is prepared. */
static inline unsigned query_start(const AttQuery *query)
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
        ATT_LOAD_REPLY((*reply->main), service_missing, query->bearer);
        (*reply->main)[ATT_VALUE + 1] = 12;
        (*reply->main)[ATT_VALUE + 2] = 0;
        hci_send_acl((*reply->main) + 1, sizeof service_missing - 1);
        return;
    }
    /* Read the two service octets in wire order before comparing the UUID. */
    const volatile uint8_t *value = query->packet + RX_L2CAP_PAYLOAD + 7;
    uint8_t low = value[0], high = value[1];
    unsigned service = low | high << 8;
    if (service == GAP)
        ATT_SEND_REPLY((*reply->main), found_gap, query->bearer);
    else if (service == GATT)
        ATT_SEND_REPLY((*reply->main), found_gatt, query->bearer);
    else
        ATT_SEND_REPLY((*reply->main), service_missing, query->bearer);
}

static void read_type(const AttQuery *query, AclReplies *replies)
{
    AclPrimary *reply = replies->primary;
    unsigned start = query_start(query);
    const LeRequest *range = &le_session.request;
    switch (query->type) {
        default:
            att_error(start, ATT_READ_BY_TYPE, 0);
            return;
        case INCLUDE:
            if (peers_state()->flashplay.pair != LE_SERIAL_PROFILE && range->start == 15 &&
                range->end == 40) {
                ATT_SEND_REPLY((*reply->main), battery_include, query->bearer);
                return;
            }
            break;
        case GATT_DECLARATION:
            if (peers_state()->flashplay.pair == LE_SERIAL_PROFILE) {
                if (start == 8) {
                    ATT_SEND_REPLY((*reply->main), gatt_values, query->bearer);
                    return;
                }
                if (start == 12 || start == 14 || start == 15) {
                    att_serial_characteristic(start);
                    return;
                }
            } else if (peers_state()->flashplay.pair == LE_HID_PROFILE) {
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
                ATT_SEND_REPLY((*reply->main), device_name, query->bearer);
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
            ATT_SEND_REPLY((*reply->main), product_id, query->bearer);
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
            if (query_start(query) == 12) {
                ATT_LOAD_REPLY((*reply->main), serial_group, query->bearer);
                enum { UUID_OFFSET = sizeof serial_group - sizeof serial_service };
                for (unsigned i = 0; i < sizeof serial_service; i++)
                    (*reply->main)[UUID_OFFSET + i] = serial_service[i];
                hci_send_acl((*reply->main) + 1, sizeof serial_group - 1);
            } else if (query_start(query) == 1)
                ATT_SEND_REPLY((*reply->main), serial_groups, query->bearer);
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
        if (start == 34 && end == LAST_HANDLE) {
            ATT_SEND_REPLY((*reply->main), uart_group, query->bearer);
            return;
        }
        if (start == 42 && end == LAST_HANDLE) {
            ATT_SEND_REPLY((*reply->main), profile_group, query->bearer);
            return;
        }
        if (start == 47 && end == LAST_HANDLE) {
            ATT_SEND_REPLY((*reply->main), battery_group, query->bearer);
            return;
        }
        if (start == 17 && end == LAST_HANDLE) {
            ATT_SEND_REPLY((*reply->main), hid_group, query->bearer);
            return;
        }
        if (start == 22 && end == LAST_HANDLE) {
            ATT_SEND_REPLY((*reply->main), touch_group, query->bearer);
            return;
        }
        if (start == 41 && end == LAST_HANDLE) {
            /* The host fills the service range again after copying the template. */
            ATT_LOAD_REPLY((*reply->main), image_group, query->bearer);
            (*reply->main)[ATT_VALUE + 1] = 41;
            (*reply->main)[ATT_VALUE + 2] = 0;
            (*reply->main)[ATT_VALUE + 3] = 49;
            (*reply->main)[ATT_VALUE + 4] = 0;
            hci_send_acl((*reply->main) + 1, sizeof image_group - 1);
            return;
        }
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
            att_mtu(peers_state()->flashplay.pair == LE_SERIAL_PROFILE ? 133 : 23);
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
