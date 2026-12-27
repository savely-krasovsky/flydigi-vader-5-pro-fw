#include "bluetooth/host.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/ram.h"

void host_acl(uint8_t *packet, uint16_t length)
{
    AclReplies replies;
    uint8_t handle_low = packet[0];
    if (handle_low == controller.connection_handle)
        classic_acl(packet, length, handle_low, &replies);
    else
        le_acl(packet, handle_low, &replies);
}
