#include "bluetooth/host.h"
#include "bluetooth/acl_reply.h"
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
    if (handle_low == controller.connection_handle)
        classic_acl(packet, length, handle_low, &replies);
    else
        le_acl(packet, handle_low, &replies);
}
