#include "bluetooth/host_acl.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/att_packet.h"
#include "bluetooth/bytes.h"
#include "bluetooth/classic_acl.h"
#include "bluetooth/host.h"
#include "bluetooth/le_session.h"
#include "bluetooth/smp.h"
#include "system/connection.h"
#include "system/peers.h"

void host_acl(uint8_t *packet, uint16_t length)
{
    AclSecondary secondary;
    uint8_t history[sizeof(PeerHistory)];
    AclMain main;
    AclScratch scratch;
    AclPrimary primary = {&scratch, &main};
    AclReplies replies = {
        .primary = &primary,
        .history = history,
        .secondary = &secondary,
    };
    uint8_t handle_low = packet[0];
    if (connection_state()->handle == handle_low) {
        classic_acl(packet, length, handle_low, &replies);
        return;
    }

    /* The two channel bytes are reused in the request record. The low
     * handle byte is the one the host already used to choose this path. */
    uint8_t *channel = (uint8_t *)&le_session.channel;
    uint8_t low = packet[6];
    channel[0] = low;
    uint8_t high = packet[7];
    channel[1] = high;
    uint16_t connection = (handle_low | (packet[1] << 8)) & 0xfff;
    connection_set_le_handle((LeHandle){connection});

    /* The host reads the type and first two payload bytes before
     * publishing the CID. Signaling reuses the first as its identifier.
     * Even requests without a handle range update the shared record. */
    LeRequest *request = &le_session.request;
    uint16_t type = bt_load16(packet + 13);
    uint8_t first = packet[9], second = packet[10];
    uint8_t *cid = (uint8_t *)&request->channel;
    cid[0] = low;
    cid[1] = high;
    uint8_t *start = (uint8_t *)&request->start;
    start[0] = first;
    start[1] = second;
    bt_copy16(&request->end, packet + 11);
    uint16_t channel_id = request->channel;
    if (channel_id == SMP_CID) {
        smp_receive(packet + RX_L2CAP_PAYLOAD, &replies);
        return;
    }
    uint8_t opcode = packet[RX_L2CAP_PAYLOAD];
    if (channel_id == LE_SIGNALING) {
        if (opcode == UPDATE_REQUEST)
            le_parameter_update(connection, first, main);
        return;
    }
    AttQuery query = {
        .opcode = opcode,
        .packet = packet,
        .bearer = {{connection, connection >> 8}, {low, high}},
        .start = {first, second},
        .type = type,
    };
    att_receive(&query, &replies);
}
