#include "bluetooth/le_receive.h"
#include "bluetooth/bytes.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/format.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_disconnect.h"
#include "bluetooth/le_length.h"
#include "bluetooth/le_meta.h"
#include "bluetooth/le_pdu.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_timing.h"
#include "bluetooth/le_window.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/transport.h"
#include "driver/crypto.h"
#include "reconstruction/catalog.h"
#include "system/assert.h"
#include <string.h>

enum { INSTANT_PASSED = 0x28, MIC_FAILURE = 0x3d, KEY_MISSING = 6, KEY_REQUEST = 5 };
const char key_request_fields[] = "Hc08c02";
static const char key_response_fields[] = "c08c04";

static void peripheral_update_complete(LeLink *link)
{
    le_update_complete(link, NULL, LE_SUCCESS);
}

static void receive_update(LeLink *link, const struct LeReceive *packet)
{
    const uint8_t *data = packet->payload + 1;
    unsigned instant = bt_read16(data, 9);
    if (le_instant_passed(instant, packet->event_count) == 1) {
        le_disconnected(link, INSTANT_PASSED);
        return;
    }

    LeParameters *parameters = &link->parameters;
    unsigned previous_interval = parameters->interval;
    parameters->window = data[0];
    parameters->window_offset = bt_read16(data, 1);
    parameters->interval = bt_read16(data, 3);
    parameters->latency = bt_read16(data, 5);
    parameters->timeout = bt_read16(data, 7);

    /* The first window straddles the old interval and the new offset.
     * Subsequent windows use the new interval and peripheral latency. */
    unsigned ppm = 500 + sleep_accuracy_ppm[parameters->hop_and_accuracy >> 5];
    unsigned previous_window = parameters->widening;
    parameters->widening = le_window_widening(parameters);
    uint16_t first = 2 * (1 + ppm * (previous_interval + parameters->window_offset) / 800);
    /* When the old window is wider, carry the excess into the first
     * event and cover both sides of the new receive window. */
    if (previous_window > first)
        parameters->widening_offset = (previous_window - first) + 2 * first;
    else
        parameters->widening_offset = 0;
    le_control(link->slot, LE_SET_INSTANT, instant);
    le_at_event(link, le_apply_update, instant - 1);
    le_after_event(link, peripheral_update_complete, instant);
}

static void receive_channels(LeLink *link, const struct LeReceive *packet)
{
    const uint8_t *data = packet->payload + 1;
    unsigned instant = bt_read16(data, 5);
    if (le_instant_passed(instant, packet->event_count) == 1) {
        le_disconnected(link, INSTANT_PASSED);
        return;
    }
    memcpy(link->parameters.channels, data, sizeof link->parameters.channels);
    le_control(link->slot, LE_SET_INSTANT, instant);
    le_at_event(link, le_apply_channels, instant - 1);
}

static void pause_data(void *context)
{
    LeLink *link = context;
    le_control(link->slot, LE_BLOCK_DATA, 1u);
}

/* Only the encryption response gates ACL traffic on acknowledgement. */
static void send_response(LeLink *link, void (*sent)(void *), unsigned opcode, const char *format,
                          ...)
{
    LE_SEND_PDU(link, sent, opcode, format);
}

static void receive_key_request(LeLink *link, const uint8_t *data)
{
    memcpy(link->master_diversifier, data + 10, sizeof link->master_diversifier);
    memcpy(link->master_iv, data + 18, sizeof link->master_iv);
    /* The peripheral response checks the role again after both copies. */
    BR23_ASSERT(link->role == 1);
    uint8_t iv[4], diversifier[8];
    random_bytes(iv, sizeof iv);
    memcpy(link->slave_iv, iv, sizeof iv);
    random_bytes(diversifier, sizeof diversifier);
    memcpy(link->slave_diversifier, diversifier, sizeof diversifier);
    send_response(link, pause_data, LL_ENC_RSP, key_response_fields, link->slave_diversifier,
                  link->slave_iv);
    if (!le_meta_event(KEY_REQUEST, catalog.key_request_fields, link->handle, data, data + 8))
        le_control_pdu(link, LL_REJECT_IND, catalog.opcode_only, KEY_MISSING);
}

/* Requests and responses carry the same RX/TX limits. The request
 * queues a reply before reporting the effective lengths to the host. */
#define READ_PEER_LENGTHS(destination, payload)                                                    \
    do {                                                                                           \
        LeDataLength *limits = (destination);                                                      \
        const uint8_t *fields = (payload);                                                         \
        limits->peer_rx = bt_read16(fields, 0);                                                    \
        limits->peer_rx_time = bt_read16(fields, 2);                                               \
        limits->peer_tx = bt_read16(fields, 4);                                                    \
        limits->peer_tx_time = bt_read16(fields, 6);                                               \
    } while (0)

static void receive_offset(LeLink *link, const uint8_t *data)
{
    /* Sample the offset before checking calibration. */
    int32_t delta = (uint32_t)data[3] << 24 | data[2] << 16 | data[1] << 8 | data[0];
    if (radio_calibrated())
        return;
    /* The save flag refers to the existing offset, before this adjustment. */
    if (data[4])
        radio_save_offset();
    radio_adjust_offset(delta);
    le_update_compensation(link->slot);
    le_control_pdu(link, LL_OFFSET_ACK, NULL);
}

void le_packet(LeLink *link, struct LeReceive *packet)
{
    enum { CONTROL_LLID = 3 };
    switch (packet->llid) {
        case LE_ACL_CONTINUATION:
        case LE_ACL_FIRST:
            le_deliver_acl(link, packet);
            return;
        case CONTROL_LLID:
            break;
        case 0:
        default:
            return;
    }

    const uint8_t *data = packet->payload + 1;
    unsigned opcode = packet->payload[0];
    switch (opcode) {
        case LL_CONNECTION_UPDATE_IND:
            receive_update(link, packet);
            break;
        case LL_CHANNEL_MAP_IND:
            receive_channels(link, packet);
            break;
        case LL_TERMINATE_IND:
            le_disconnected(link, data[0]);
            break;
        case LL_ENC_REQ:
            BR23_ASSERT(link->role == 1);
            receive_key_request(link, data);
            break;
        case LL_START_ENC_RSP:
            le_control(link->slot, LE_TX_ENCRYPTION, 1u);
            link->encrypted = 1;
            le_control_pdu(link, LL_START_ENC_RSP, NULL);
            break;
        case LL_FEATURE_REQ:
            memcpy(le_info.peer_features, data, sizeof le_info.peer_features);
            le_control_pdu(link, LL_FEATURE_RSP, catalog.literals.ll_feature_fields,
                           le_info.features);
            break;
        case LL_FEATURE_RSP:
            memcpy(le_info.peer_features, data, sizeof le_info.peer_features);
            break;
        case LL_PAUSE_ENC_REQ:
            le_control(link->slot, LE_RX_ENCRYPTION, 0u);
            le_control_pdu(link, LL_PAUSE_ENC_RSP, NULL);
            break;
        case LL_PAUSE_ENC_RSP:
            le_control(link->slot, LE_TX_ENCRYPTION, 0u);
            link->encrypted = 0;
            break;
        case LL_VERSION_IND:
            le_info.peer_version = data[0];
            le_info.peer_company = bt_read16(data, 1);
            le_info.peer_subversion = bt_read16(data, 3);
            if (!link->procedures[link->read].actions)
                le_control_pdu(link, LL_VERSION_IND, catalog.literals.byte_two_words,
                               le_info.version, le_info.manufacturer, le_info.subversion);
            break;
        case LL_LENGTH_REQ: {
            LeDataLength *length = &link->length;
            READ_PEER_LENGTHS(length, data);
            le_negotiate_length(link);
            le_control_pdu(link, LL_LENGTH_RSP, catalog.literals.ll_length_fields, length->local_rx,
                           length->local_rx_time, length->local_tx, length->local_tx_time);
            le_length_changed(link);
            break;
        }
        case LL_LENGTH_RSP:
            READ_PEER_LENGTHS(&link->length, data);
            le_negotiate_length(link);
            le_length_changed(link);
            break;
        case LL_CALIBRATION_REQ: {
            unsigned status = radio_calibrated() == 0 ? 0 : 255;
            hci_event(0xfe, catalog.literals.opcode_reason, 1, 1);
            le_control_pdu(link, LL_CALIBRATION_RSP, catalog.literals.ll_vendor_fields, status,
                           status, 6);
            break;
        }
        case LL_VENDOR_READY:
            le_control_pdu(link, LL_VENDOR_REQUEST, catalog.literals.ll_vendor_fields, 6, 1, 0);
            controller_post(0x40000b, 0);
            break;
        case LL_OFFSET_IND:
            receive_offset(link, data);
            break;
        case LL_UNKNOWN_RSP:
        case LL_REJECT_EXT_IND:
        case LL_PING_RSP:
        case LL_PHY_UPDATE_IND:
        case LL_VENDOR_STATUS:
            break;
        case LL_CONNECTION_PARAM_REQ:
            le_control_pdu(link, LL_UNKNOWN_RSP, catalog.opcode_only, opcode);
            goto invalid;
        case LL_ENC_RSP:
        case LL_START_ENC_REQ:
        case LL_REJECT_IND:
        case LL_PERIPHERAL_FEATURE_REQ:
        case LL_CONNECTION_PARAM_RSP:
            goto invalid;
        case LL_PING_REQ:
        case LL_PHY_REQ:
            le_control_pdu(link, LL_UNKNOWN_RSP, catalog.opcode_only, opcode);
            break;
        default:
            if (link->encrypted)
                le_disconnect_complete((uint8_t)link->handle, MIC_FAILURE);
            else
                le_control_pdu(link, LL_UNKNOWN_RSP, catalog.opcode_only, opcode);
            break;
    }
    le_control_action(LL_RECEIVE | packet->payload[0], link, packet);
    le_run_procedure(link, packet);
    return;

invalid:
    cpu_assert_debug();
    for (;;) {
    }
}
