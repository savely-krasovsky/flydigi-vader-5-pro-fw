#include "bluetooth/lmp.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_opcode.h"
#include "reconstruction/catalog.h"
#include <string.h>

/* The Classic handle operations share the BR23 LMP code section.
 * ACL transmission and disconnection both call the local handle lookup. */
#pragma code_seg(".text.classic_lmp_code.handle")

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

int classic_disconnect(unsigned handle, uint8_t reason)
{
    enum { DISCONNECT_COMMAND = 0x0406, LOCAL_HOST = 0x16, ESCO = 2 };
    enum { REMOVE_ESCO = 13, WAIT_REMOVE_SCO = 83, WAIT_REMOVE_ESCO = 85 };

    if (lmp_by_handle(handle))
        return controller_link_command(handle, 2, DISCONNECT_COMMAND, reason);
    if (!handle)
        return 1;

    /* Synchronous links use a local termination reason independently of
     * the reason in the host command. The PDU carries the air handle. */
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c) {
        EscoConnection *audio = c->esco;
        if (!audio || audio->handle != handle)
            continue;
        if (audio->link_type == ESCO) {
            lmp_request(c, literals.remove_esco_fields, LMP_ESCAPE_EXTENDED, REMOVE_ESCO,
                        audio->parameters.handle, LOCAL_HOST);
            c->step = WAIT_REMOVE_ESCO;
        } else {
            lmp_request(c, literals.remove_sco_fields, LMP_REMOVE_SCO_LINK_REQUEST,
                        audio->parameters.handle, LOCAL_HOST);
            c->step = WAIT_REMOVE_SCO;
        }
    }
    return 0;
}
