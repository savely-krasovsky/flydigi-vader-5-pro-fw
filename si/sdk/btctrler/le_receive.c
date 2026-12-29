#include "sdk/btctrler/le_receive.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/controller_mail.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_callbacks.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_disconnect.h"
#include "sdk/btctrler/le_length.h"
#include "sdk/btctrler/le_meta.h"
#include "sdk/btctrler/le_pdu.h"
#include "sdk/btctrler/le_peripheral.h"
#include "sdk/btctrler/le_timing.h"
#include "sdk/btctrler/le_watchdog.h"
#include "sdk/btctrler/le_window.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/transport.h"
#include "kernel/assert.h"
#include <string.h>

static const char key_request_fields[] = "Hc08c02";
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
        le_disconnected(link, HCI_INSTANT_PASSED);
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
    unsigned ppm = LE_LOCAL_ACCURACY_PPM +
                   sleep_accuracy_ppm[parameters->hop_and_accuracy >> LE_ACCURACY_SHIFT];
    unsigned previous_window = parameters->widening;
    parameters->widening = le_window_widening(parameters);
    uint16_t first =
        2 * (1 + ppm * (previous_interval + parameters->window_offset) / LE_INTERVALS_PER_US);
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
        le_disconnected(link, HCI_INSTANT_PASSED);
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

/* As le_control_pdu, with a callback for the time when the PDU is sent. */
static void send_response(LeLink *link, void (*sent)(void *), unsigned opcode, const char *format,
                          ...)
{
    LE_SEND_PDU(link, sent, opcode, format);
}

typedef struct {
    uint8_t random[8], diversifier[2], session_diversifier[8], iv[4];
} LeEncryptionRequest;

_Static_assert(sizeof(LeEncryptionRequest) == 22, "LL_ENC_REQ");

static void receive_key_request(LeLink *link, const uint8_t *data)
{
    const LeEncryptionRequest *request = (const LeEncryptionRequest *)data;
    memcpy(link->master_diversifier, request->session_diversifier, sizeof link->master_diversifier);
    memcpy(link->master_iv, request->iv, sizeof link->master_iv);
    BR23_ASSERT(link->role == LE_ROLE_PERIPHERAL);
    uint8_t iv[4], diversifier[8];
    random_bytes(iv, sizeof iv);
    memcpy(link->slave_iv, iv, sizeof iv);
    random_bytes(diversifier, sizeof diversifier);
    memcpy(link->slave_diversifier, diversifier, sizeof diversifier);
    send_response(link, pause_data, LL_ENC_RSP, key_response_fields, link->slave_diversifier,
                  link->slave_iv);
    if (!le_meta_event(LE_META_KEY_REQUEST, key_request_fields, link->handle, request->random,
                       request->diversifier))
        le_control_pdu(link, LL_REJECT_IND, opcode_only, HCI_KEY_MISSING);
}

/* A request and a response have the same fields. */
static void read_peer_lengths(LeDataLength *limits, const uint8_t *fields)
{
    limits->peer_rx = bt_read16(fields, 0);
    limits->peer_rx_time = bt_read16(fields, 2);
    limits->peer_tx = bt_read16(fields, 4);
    limits->peer_tx_time = bt_read16(fields, 6);
}

static void receive_offset(LeLink *link, const uint8_t *data)
{
    int32_t delta = (int32_t)bt_load32(data);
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
    switch (packet->llid) {
        case LE_ACL_CONTINUATION:
        case LE_ACL_FIRST:
            le_deliver_acl(link, packet);
            return;
        case LE_CONTROL_LLID:
            break;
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
            BR23_ASSERT(link->role == LE_ROLE_PERIPHERAL);
            receive_key_request(link, data);
            break;
        case LL_START_ENC_RSP:
            le_control(link->slot, LE_TX_ENCRYPTION, 1u);
            link->encrypted = 1;
            le_control_pdu(link, LL_START_ENC_RSP, NULL);
            break;
        case LL_FEATURE_REQ:
            memcpy(le_info.peer_features, data, sizeof le_info.peer_features);
            le_control_pdu(link, LL_FEATURE_RSP, "c08", le_info.features);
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
                le_control_pdu(link, LL_VERSION_IND, "122", le_info.version, le_info.manufacturer,
                               le_info.subversion);
            break;
        case LL_LENGTH_REQ: {
            LeDataLength *length = &link->length;
            read_peer_lengths(length, data);
            le_negotiate_length(link);
            le_control_pdu(link, LL_LENGTH_RSP, "2222", length->local_rx, length->local_rx_time,
                           length->local_tx, length->local_tx_time);
            le_length_changed(link);
            break;
        }
        case LL_LENGTH_RSP:
            read_peer_lengths(&link->length, data);
            le_negotiate_length(link);
            le_length_changed(link);
            break;
        case LL_CALIBRATION_REQ: {
            unsigned status = radio_calibrated() == 0 ? 0 : 255;
            hci_event(HCI_EVENT_TEST_CONNECTION, "11", 1, 1);
            le_control_pdu(link, LL_CALIBRATION_RSP, "111", status, status, 6);
            break;
        }
        case LL_VENDOR_READY:
            le_control_pdu(link, LL_VENDOR_REQUEST, "111", 6, 1, 0);
            controller_post(CONTROLLER_LE_VENDOR_READY, 0);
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
            le_control_pdu(link, LL_UNKNOWN_RSP, opcode_only, opcode);
            cpu_assert_debug();
        case LL_ENC_RSP:
        case LL_START_ENC_REQ:
        case LL_REJECT_IND:
        case LL_PERIPHERAL_FEATURE_REQ:
        case LL_CONNECTION_PARAM_RSP:
            cpu_assert_debug();
        case LL_PING_REQ:
        case LL_PHY_REQ:
            le_control_pdu(link, LL_UNKNOWN_RSP, opcode_only, opcode);
            break;
        default:
            if (link->encrypted)
                le_disconnect_complete((uint8_t)link->handle, HCI_MIC_FAILURE);
            else
                le_control_pdu(link, LL_UNKNOWN_RSP, opcode_only, opcode);
            break;
    }
    le_control_action(LL_RECEIVE | packet->payload[0], link, packet);
    le_run_procedure(link, packet);
}
