#include "bluetooth/lmp.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include <string.h>

LmpConnection *lmp_by_handle(unsigned handle)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->handle && c->handle == handle)
            return c;
    return NULL;
}

void lmp_send_acl(const uint8_t *packet, unsigned size)
{
    enum { HEADER = 4, CONTINUATION = 0x10, ACL_SENT = 10 };
    LmpConnection *connection = lmp_by_handle(bt_read16(packet, 0) & HANDLE_MASK);
    if (!connection)
        return;
    unsigned length = size - HEADER;
    TransmitPacket *tx = transmit_alloc(length);
    memcpy(tx->data, packet + HEADER, length);
    tx->offset = 0;
    tx->length = length;
    tx->event_after = ACL_SENT;
    tx->llid = (packet[1] & 0xf0) == CONTINUATION ? ACL_CONTINUATION : ACL_START;
    radio_enqueue(connection->link, tx);
}

LmpConnection *lmp_by_esco(unsigned handle)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->esco && c->esco->handle == handle)
            return c;
    return NULL;
}
