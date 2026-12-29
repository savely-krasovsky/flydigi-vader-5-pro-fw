#include "sdk/btctrler/lmp_handle.h"
#include "sdk/btctrler/activity.h"
#include "sdk/btctrler/bulk.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_radio.h"
#include "sdk/btctrler/controller_mail.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_command.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_scan.h"
#include "kernel/assert.h"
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
    /* The flags of the packet boundary are in the high half of the handle word. */
    enum { HEADER = 4, BOUNDARY_MASK = 0xf0, CONTINUATION = 0x10 };
    LmpConnection *connection = lmp_by_handle(bt_read16(packet, 0) & HANDLE_MASK);
    if (!connection)
        return;
    unsigned length = size - HEADER;
    TransmitPacket *tx = transmit_alloc(length);
    memcpy(tx->data, packet + HEADER, length);
    tx->offset = 0;
    tx->length = length;
    tx->event_after = LINK_PACKET_SENT;
    tx->llid = (packet[1] & BOUNDARY_MASK) == CONTINUATION ? ACL_CONTINUATION : ACL_START;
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
    if (lmp_by_handle(handle))
        return controller_link_command(handle, 2, HCI_DISCONNECT, reason);
    if (!handle)
        return 1;

    /* Synchronous links use a local termination reason independently of
     * the reason in the host command. The PDU carries the air handle. */
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c) {
        EscoConnection *audio = c->esco;
        if (!audio || audio->handle != handle)
            continue;
        if (audio->link_type == LINK_TYPE_ESCO) {
            lmp_request(c, "b04", LMP_ESCAPE_EXTENDED, LMP_EXT_REMOVE_ESCO,
                        audio->parameters.handle, HCI_LOCAL_HOST_TERMINATED);
            c->step = WAIT_REMOVE_ESCO_RESPONSE;
        } else {
            lmp_request(c, "b03", LMP_REMOVE_SCO_LINK_REQUEST, audio->parameters.handle,
                        HCI_LOCAL_HOST_TERMINATED);
            c->step = WAIT_REMOVE_SCO_RESPONSE;
        }
    }
    return 0;
}

static uint8_t active_acl_links(void)
{
    LmpConnection *item = connections;
    uint8_t active = 0;
    for (; item < connections + BR_EDR_LINKS; ++item) {
        if (item->handle && !(item->link->link_flags & LINK_TWS))
            ++active;
    }
    return active;
}

void classic_reset(void)
{
    BR23_ASSERT(!active_acl_links());
    lmp_cancel_page();
    lmp_cancel_inquiry_scan();
    lmp_cancel_page_scan();
    activity_close_all();
    classic_cancel_supervision();
    bulk_start();
    classic_state_reset();
    lmp_reset_connections();
}
