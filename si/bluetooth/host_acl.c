#include "bluetooth/host.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/att.h"
#include "bluetooth/bytes.h"
#include "bluetooth/smp.h"
#include "reconstruction/ram.h"
#include "storage/profiles.h"

void host_acl(uint8_t *packet, uint16_t length)
{
    AclSecondary secondary;
    uint8_t history[sizeof(PeerHistory)];
    AclTransfer transfer;
    AclPrimary primary;
    AclReplies replies = {
        .primary = &primary,
        .transfer = &transfer,
        .history = history,
        .secondary = &secondary,
    };
    uint8_t handle_low = packet[0];
    if (handle_low == controller.connection_handle) {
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
    switch (request->channel) {
        case SMP_CID:
            smp_receive(packet + 8, &replies);
            break;
        case LE_SIGNALING:
            if (packet[8] == UPDATE_REQUEST)
                le_parameter_update(connection, first, primary.standard);
            break;
        default: {
            uint8_t opcode = packet[8];
            AttBearer bearer = {{connection, connection >> 8}, {low, high}};
            if (opcode == ATT_WRITE)
                att_write_request(handle_id, packet + 11, packet[4] - 3);
            else if (opcode == ATT_WRITE_COMMAND)
                att_write_command(packet + 11, packet[4] - 3, transfer.serial);
            else if (opcode == ATT_READ)
                att_read(handle_id, bearer, &primary);
            else if (opcode == ATT_READ_BLOB)
                att_read_blob(handle_id);
            else {
                AttQuery query = {packet + 8, bearer, handle_id, type, opcode};
                att_discover(&query, &replies);
            }
            break;
        }
    }
}
