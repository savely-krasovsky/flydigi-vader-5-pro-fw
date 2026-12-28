#include "bluetooth/classic_acl.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/bytes.h"
#include "bluetooth/channels.h"
#include "bluetooth/classic_session.h"
#include "bluetooth/classic_templates.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_input.h"
#include "bluetooth/host.h"
#include "bluetooth/sdp.h"
#include "bluetooth/services.h"
#include "bluetooth/signaling.h"
#include "system/connection.h"
#include "system/mode_state.h"
#include "system/pacing.h"

enum { SERVICE_SEARCH = 2, SERVICE_ATTRIBUTE = 4, SEARCH_ATTRIBUTE = 6 };
enum { HID_GET_REPORT = 0x41, HID_SUSPEND = 0x15 };

typedef struct {
    uint8_t handle, transaction[2];
} SearchRequest;

static inline void search_channel(SearchReply *reply, uint8_t handle)
{
    reply->handle = handle;
    const uint8_t *channel = (const uint8_t *)&classic_session.channels.remote_sdp;
    reply->channel[0] = channel[0];
    reply->channel[1] = channel[1];
}

static inline void send_search(SearchReply *reply, SearchRequest origin, unsigned size)
{
    reply->transaction[0] = origin.transaction[0];
    reply->transaction[1] = origin.transaction[1];
    hci_send_acl((uint8_t *)reply + 1, size - 1);
    pacing_set_sent(pacing_state()->sent + 1);
}

/* Empty replies contain their H4 header. For a match the catalog holds
 * just the SDP PDU, so the host builds the header before copying it. */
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
    reply->acl_size[0] = length + 4;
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
    /* Short search replies keep the transaction from this packet.
     * The paged attribute sender uses the shared transfer state. */
    SearchRequest origin = {.handle = request.handle};
    origin.transaction[0] = request.identifier;
    classic_session.sdp.transaction[0] = origin.transaction[0];
    origin.transaction[1] = packet[10];
    classic_session.sdp.transaction[1] = origin.transaction[1];
    switch (packet[8]) {
        case SERVICE_SEARCH:
            packet[8] = 0;
            switch (bt_load16(packet + (request.argument[0] == 10 ? 18 : 16))) {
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
            /* Of the big-endian record handle only its second and fourth
             * octets participate in the lookup. */
            uint8_t size = packet[20];
            uint8_t group = packet[14];
            uint8_t continuation = packet[21 + size];
            uint8_t record = packet[16];
            if (!continuation)
                classic_session.sdp_phase = SDP_IDLE;
            unsigned handle = group << 8 | record;
            if (handle == 0x100)
                sdp_attributes(SDP_HID, SDP_ATTRIBUTE_REPLY);
            else if (handle == 0x101)
                sdp_attributes(SDP_PNP, SDP_ATTRIBUTE_REPLY);
            break;
        }
        case SEARCH_ATTRIBUTE: {
            packet[8] = 0;
            uint8_t low = packet[16], high = packet[17];
            if (!low && !high) {
                low = packet[18];
                high = packet[19];
            }
            unsigned service = low | high << 8;
            if (packet[length - 3] != 2 && !packet[length - 1])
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
    }
}

static void hid_control(const uint8_t *packet, uint8_t report)
{
    if (packet[8] == HID_SUSPEND) {
        connection_set_wired_requested(1);
    } else if ((packet[8] & 0xa0) != 0xa0) {
        if (packet[8] == HID_GET_REPORT && report == 4 && mode_state()->mode == MODE_BLUETOOTH)
            hid_handshake(2);
        else
            hid_handshake(0);
    }
}

void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle, AclReplies *replies)
{
    bt_copy16(&classic_session.channel, packet + 6);
    ClassicRequest request = {.handle = handle};
    uint8_t *argument = (uint8_t *)&classic_session.channel_argument;
    request.identifier = packet[9];
    classic_session.request_id = request.identifier;
    request.argument[0] = packet[12];
    argument[0] = request.argument[0];
    request.argument[1] = packet[13];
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
