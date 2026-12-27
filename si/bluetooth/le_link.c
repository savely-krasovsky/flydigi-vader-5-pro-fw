#include "bluetooth/le_link.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/transport.h"

LeLayer le_layer;

enum { HANDLE_BITS = 0xfff };

LeLink *le_find(unsigned handle)
{
    if (le_layer.count) {
        ListHead *head = &le_layer.links;
        for (ListHead *entry = head->next; entry != head; entry = entry->next) {
            LeLink *link = le_link_from_entry(entry);
            if (link->handle == handle)
                return link;
        }
    }
    return NULL;
}

void le_push_acl(const uint8_t *packet)
{
    unsigned handle = bt_read16(packet, 0) & HANDLE_BITS;
    le_send_acl(handle, packet, bt_read16(packet, 2));
}

/* The receive DMA buffer already has room immediately before its payload
 * for the host ACL header. The host returns this same pointer on release. */
void le_deliver_acl(LeLink *link, struct LeReceive *packet)
{
    uint8_t length = packet->length;
    if (!length)
        return;
    uint8_t *acl = packet->acl_header;
    acl[0] = link->handle;
    unsigned llid = (packet->header >> LE_LLID_SHIFT) & 3;
    if (llid == LE_ACL_FIRST || llid == LE_ACL_CONTINUATION)
        acl[1] = (link->handle >> 8) | (llid << 4);
    acl[2] = length;
    acl[3] = 0;
    hci_transport->write(HCI_ACL, acl, length + LE_ACL_HEADER);
}

void le_receive_data(LeLink *link, struct LeReceive *packet)
{
    unsigned llid = (packet->header >> LE_LLID_SHIFT) & 3;
    if (llid == LE_ACL_FIRST || llid == LE_ACL_CONTINUATION)
        le_deliver_acl(link, packet);
}

void le_release_acl(uint8_t *acl)
{
    le_dma_release(acl - offsetof(struct LeReceive, acl_header));
}

bool le_instant_passed(uint16_t instant, uint16_t current)
{
    return instant == current || (uint16_t)(instant - current) >= 0x7fff;
}
