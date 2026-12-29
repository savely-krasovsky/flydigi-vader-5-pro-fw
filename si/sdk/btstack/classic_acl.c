#include "sdk/btstack/classic_acl.h"
#include "sdk/btstack/acl_reply.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/channels.h"
#include "sdk/btstack/classic_session.h"
#include "sdk/btstack/classic_templates.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/hid_input.h"
#include "include_lib/btstack/host.h"
#include "sdk/btstack/sdp.h"
#include "sdk/btstack/services.h"
#include "sdk/btstack/signaling.h"
#include "system/connection.h"
#include "system/mode_state.h"
#include "system/pacing.h"

enum { SERVICE_SEARCH = 2, SERVICE_ATTRIBUTE = 4, SEARCH_ATTRIBUTE = 6 };
/* Transactions of the HID control channel, with their type in the high nibble. */
enum { HID_GET_INPUT_REPORT = 0x41, HID_VIRTUAL_CABLE_UNPLUG = 0x15, HID_DATA = 0xa0 };
enum { HANDSHAKE_SUCCESS = 0, HANDSHAKE_INVALID_REPORT_ID = 2, BATTERY_REPORT = 4 };

/* Offsets in a received SDP request. Its fields are big endian. A search has a
 * sequence of UUIDs, and an attribute request the handle of a record. */
enum {
    RX_TRANSACTION = RX_IDENTIFIER,
    RX_PARAMETER_SIZE = RX_VALUE,
    RX_PARAMETERS = RX_PARAMETER_SIZE + 1,
    RX_UUID = RX_PARAMETERS + 3,
    RX_LONG_UUID_LOW = RX_UUID + 2,
    RX_RECORD_GROUP = RX_PARAMETERS + 1,
    RX_RECORD_NUMBER = RX_PARAMETERS + 3,
    RX_ATTRIBUTES_SIZE = RX_PARAMETERS + 7,
    RX_ATTRIBUTES = RX_ATTRIBUTES_SIZE + 1
};

/* The parameters of a search for one UUID of 32 bits take 10 bytes. */
enum { LONG_UUID_SEARCH = 10 };
enum { HID_RECORD = 0x100, PNP_RECORD = 0x101 };

typedef struct {
    uint8_t handle, transaction[2];
} SearchRequest;

static inline void search_channel(SearchReply *reply, uint8_t handle)
{
    reply->handle = handle;
    copy_channel(reply->channel, &classic_session.channels.remote_sdp);
}

static inline void send_search(SearchReply *reply, SearchRequest origin, unsigned size)
{
    reply->transaction[0] = origin.transaction[0];
    reply->transaction[1] = origin.transaction[1];
    hci_send_acl((uint8_t *)reply + H4_HANDLE, size - H4_HANDLE);
    pacing_set_sent(pacing_state()->sent + 1);
}

/* The empty replies of classic_templates.h are whole packets, the others just the
 * PDU. */
static inline void search_empty(SearchReply *reply, SearchRequest origin, const uint8_t *packet,
                                unsigned size)
{
    uint8_t *bytes = (uint8_t *)reply;
    for (unsigned i = 0; i < size; ++i)
        bytes[i] = packet[i];
    search_channel(reply, origin.handle);
    send_search(reply, origin, size);
}

static inline void search_records(SearchReply *reply, SearchRequest origin, const uint8_t *handles,
                                  unsigned length)
{
    reply->type = HCI_ACL;
    reply->flags = HCI_ACL_FIRST;
    reply->acl_size[0] = length + L2CAP_HEADER;
    reply->acl_size[1] = 0;
    reply->length[0] = length;
    reply->length[1] = 0;
    search_channel(reply, origin.handle);
    uint8_t *pdu = (uint8_t *)reply + offsetof(SearchReply, pdu);
    for (unsigned i = 0; i < length; ++i)
        pdu[i] = handles[i];
    send_search(reply, origin, offsetof(SearchReply, pdu) + length);
}

static void sdp_receive(uint8_t *packet, uint16_t length, ClassicRequest request,
                        SearchReply *reply)
{
    /* Only sdp_attributes takes the transaction from the session. */
    SearchRequest origin = {.handle = request.handle};
    origin.transaction[0] = request.identifier;
    classic_session.sdp.transaction[0] = origin.transaction[0];
    origin.transaction[1] = packet[RX_TRANSACTION + 1];
    classic_session.sdp.transaction[1] = origin.transaction[1];
    switch (packet[RX_CODE]) {
        case SERVICE_SEARCH:
            packet[RX_CODE] = 0;
            switch (bt_load16(
                packet + (request.argument[0] == LONG_UUID_SEARCH ? RX_LONG_UUID_LOW : RX_UUID))) {
                case SDP_ALL:
                    search_records(reply, origin, both_handles, sizeof both_handles);
                    break;
                case SDP_PNP:
                    search_records(reply, origin, pnp_handle, sizeof pnp_handle);
                    break;
                case SDP_HID:
                    search_records(reply, origin, hid_handle, sizeof hid_handle);
                    break;
                default:
                    search_empty(reply, origin, empty_search, sizeof empty_search);
                    break;
            }
            break;
        case SERVICE_ATTRIBUTE: {
            /* Two of the four octets of the handle are enough here. */
            uint8_t size = packet[RX_ATTRIBUTES_SIZE];
            uint8_t group = packet[RX_RECORD_GROUP];
            uint8_t continuation = packet[RX_ATTRIBUTES + size];
            uint8_t record = packet[RX_RECORD_NUMBER];
            if (!continuation)
                classic_session.sdp_phase = SDP_IDLE;
            unsigned handle = group << 8 | record;
            if (handle == HID_RECORD)
                sdp_attributes(SDP_HID, SDP_ATTRIBUTE_REPLY);
            else if (handle == PNP_RECORD)
                sdp_attributes(SDP_PNP, SDP_ATTRIBUTE_REPLY);
            break;
        }
        case SEARCH_ATTRIBUTE: {
            packet[RX_CODE] = 0;
            uint8_t low = packet[RX_UUID], high = packet[RX_UUID + 1];
            if (!low && !high) {
                low = packet[RX_LONG_UUID_LOW];
                high = packet[RX_LONG_UUID_LOW + 1];
            }
            unsigned service = low | high << 8;
            /* The request ends with a continuation, of either a zero or a size of
             * two and an offset. */
            if (packet[length - 3] != SDP_CONTINUATION_SIZE && !packet[length - 1])
                classic_session.sdp_phase = SDP_IDLE;
            switch (service) {
                case SDP_ALL:
                    sdp_attributes(SDP_ALL, SDP_SEARCH_ATTRIBUTE_REPLY);
                    break;
                case SDP_HID:
                    sdp_attributes(SDP_HID, SDP_SEARCH_ATTRIBUTE_REPLY);
                    break;
                case SDP_PNP:
                    sdp_attributes(SDP_PNP, SDP_SEARCH_ATTRIBUTE_REPLY);
                    break;
                default:
                    search_empty(reply, origin, empty_attributes, sizeof empty_attributes);
                    break;
            }
            break;
        }
        default:
            break;
    }
}

static void hid_control(const uint8_t *packet, uint8_t report)
{
    if (packet[RX_CODE] == HID_VIRTUAL_CABLE_UNPLUG) {
        connection_set_wired_requested(1);
    } else if ((packet[RX_CODE] & HID_DATA) != HID_DATA) {
        if (packet[RX_CODE] == HID_GET_INPUT_REPORT && report == BATTERY_REPORT &&
            mode_state()->mode == MODE_BLUETOOTH)
            hid_handshake(HANDSHAKE_INVALID_REPORT_ID);
        else
            hid_handshake(HANDSHAKE_SUCCESS);
    }
}

void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle, AclReplies *replies)
{
    bt_copy16(&classic_session.channel, packet + RX_CHANNEL);
    ClassicRequest request = {.handle = handle};
    uint8_t *argument = (uint8_t *)&classic_session.channel_argument;
    request.identifier = packet[RX_IDENTIFIER];
    classic_session.request_id = request.identifier;
    request.argument[0] = packet[RX_VALUE];
    argument[0] = request.argument[0];
    request.argument[1] = packet[RX_VALUE + 1];
    argument[1] = request.argument[1];

    uint16_t channel = classic_session.channel;
    if (channel == SIGNALING_CHANNEL)
        channels_signal(packet, request, &replies->secondary->signal);
    else if (channel == classic_session.channels.local_sdp)
        sdp_receive(packet, length, request, &replies->secondary->search);
    else if (channel == classic_session.channels.local_control)
        hid_control(packet, request.identifier);
    else if (channel == classic_session.channels.local_interrupt)
        hid_output(packet, request);
}
