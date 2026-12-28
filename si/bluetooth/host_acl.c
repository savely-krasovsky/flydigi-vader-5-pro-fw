#include "bluetooth/host.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/att.h"
#include "bluetooth/bytes.h"
#include "bluetooth/smp.h"
#include "reconstruction/ram.h"
#include "storage/profiles.h"

__attribute__((minsize)) void host_acl(uint8_t *packet, uint16_t length)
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
    if (controller.connection_handle == handle_low) {
        classic_acl(packet, length, handle_low, &replies);
        return;
    }

    /* The two channel bytes are reused in the request record. The low
     * handle byte is the one the host already used to choose this path. */
    uint8_t *channel = (uint8_t *)&controller.att_channel;
    uint8_t low = packet[6];
    channel[0] = low;
    uint8_t high = packet[7];
    channel[1] = high;
    uint8_t *handle = (uint8_t *)&controller.le_handle.value;
    handle[0] = handle_low;
    handle[1] = packet[1];
    uint16_t connection = controller.le_handle.value & 0xfff;
    controller.le_handle.value = connection;

    /* The host reads the type and first two payload bytes before
     * publishing the CID. Signaling reuses the first as its identifier.
     * Even requests without a handle range update the shared record. */
    LeRequest *request = &controller.le_request;
    uint16_t type = bt_load16(packet + 13);
    uint8_t first = packet[9], second = packet[10];
    uint8_t *cid = (uint8_t *)&request->channel;
    cid[0] = low;
    cid[1] = high;
    uint8_t *start = (uint8_t *)&request->start;
    start[0] = first;
    start[1] = second;
    bt_copy16(&request->end, packet + 11);
    uint16_t handle_id = first | second << 8;
    switch (__builtin_expect(request->channel, SMP_CID)) {
        case SMP_CID:
            smp_receive(packet + 8, &replies);
            break;
        case LE_SIGNALING:
            if (packet[8] == UPDATE_REQUEST)
                le_parameter_update(connection, first, main);
            break;
        default: {
            AttQuery query = {
                .pdu = packet + 8,
                .l2cap_length = packet + 4,
                .bearer = {{connection, connection >> 8}, {low, high}},
                .start = handle_id,
                .type = type,
            };
            att_receive(&query, &replies);
            break;
        }
    }
}
