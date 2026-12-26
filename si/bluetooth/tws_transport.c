#include "bluetooth/tws.h"
#include "reconstruction/ram.h"
#include "system/buffer.h"
#include <string.h>

TransmitPacket *tws_tx_alloc(unsigned size)
{
    TransmitPacket *packet = buffer_alloc(controller.tws_tx, size + sizeof *packet);
    if (packet) {
        memset(packet, 0, sizeof *packet);
        packet->llid = ACL_START;
    }
    return packet;
}

unsigned tws_tx_space(void)
{
    return buffer_largest(controller.tws_tx);
}

void tws_request(unsigned task)
{
    controller.tws_requests |= 1u << task;
}
