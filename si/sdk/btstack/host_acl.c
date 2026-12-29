#include "sdk/btstack/host_acl.h"
#include "sdk/btstack/acl_reply.h"
#include "include_lib/btstack/att_packet.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btstack/classic_acl.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btstack/bond_store.h"
#include "include_lib/btstack/gatt.h"
#include "sdk/btstack/le_acl.h"
#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/le_session.h"
#include "sdk/btstack/smp.h"
#include "system/connection.h"

void host_acl(uint8_t *packet, uint16_t length)
{
    AclSecondary secondary;
    /* Keep the record area out of every handler's call stack. Even a
     * request that never uses it must leave the previous contents alone. */
    uint8_t bond_workspace[LE_BOND_WORKSPACE];
    AclMain main;
    AclScratch scratch;
    AclPrimary primary = {&scratch, &main};
    AclReplies replies = {
        .primary = &primary,
        .bond_workspace = bond_workspace,
        .secondary = &secondary,
    };
    uint8_t handle_low = packet[0];
    if (connection_state()->handle == handle_low) {
        classic_acl(packet, length, handle_low, &replies);
        return;
    }

    uint8_t *channel = (uint8_t *)&le_session.channel;
    uint8_t low = packet[RX_CHANNEL];
    channel[0] = low;
    uint8_t high = packet[RX_CHANNEL + 1];
    channel[1] = high;
    uint16_t connection = (handle_low | (packet[1] << 8)) & HANDLE_MASK;
    connection_set_le_handle((LeHandle){connection});

    /* Every request fills the record, also one that has no range of handles.
     * In a signal, the first byte of the start is the identifier. */
    LeRequest *request = &le_session.request;
    uint16_t type = bt_load16(packet + RX_ATT_TYPE);
    uint8_t first = packet[RX_ATT_START], second = packet[RX_ATT_START + 1];
    uint8_t *cid = (uint8_t *)&request->channel;
    cid[0] = low;
    cid[1] = high;
    uint8_t *start = (uint8_t *)&request->start;
    start[0] = first;
    start[1] = second;
    bt_copy16(&request->end, packet + RX_ATT_END);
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
