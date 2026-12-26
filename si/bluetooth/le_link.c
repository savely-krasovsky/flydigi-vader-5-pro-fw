#include "bluetooth/le_link.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_tx.h"
#include "bluetooth/transport.h"
#include "system/fault.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include <string.h>

LeLayer le_layer;

enum { ACL_HEADER = 4, HANDLE_BITS = 0xfff, FIRST = 2, CONTINUATION = 1 };

void *le_allocate(unsigned size)
{
    void *data = malloc(size);
    if (!data) {
        trace_caller();
        cpu_assert_debug();
        for (;;) {
        }
    }
    memset(data, 0, size);
    return data;
}

void le_release(void *data)
{
    free(data);
}

LeLink *le_find(unsigned handle)
{
    if (le_layer.count) {
        ListHead *head = &le_layer.links;
        for (ListHead *entry = head->next; entry != head; entry = entry->next) {
            LeLink *link = (LeLink *)((uint8_t *)entry - offsetof(LeLink, entry));
            if (link->handle == handle)
                return link;
        }
    }
    return NULL;
}

void le_send_acl(unsigned handle, const uint8_t *packet, int length)
{
    LeLink *link = le_find(handle);
    if (!link)
        return;
    unsigned continuation = packet[1] & 0x10;
    LeTransfer *transfer = le_alloc_checked(sizeof *transfer);
    if (!transfer) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    transfer->fragments = 0;
    const uint8_t *payload = packet + ACL_HEADER;
    do {
        int limit = link->length.tx;
        uint8_t size = length < limit ? length : limit;
        unsigned llid = (continuation || transfer->fragments) ? CONTINUATION : FIRST;
        le_send_data(link->slot, llid, payload, size);
        ++transfer->fragments;
        length -= size;
        payload += size;
    } while (length);
    critical_enter();
    le_add_tail(&transfer->entry, &link->outstanding);
    interrupt_unlock();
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
    if (llid == FIRST || llid == CONTINUATION)
        acl[1] = (link->handle >> 8) | (llid << 4);
    acl[2] = length;
    acl[3] = 0;
    hci_transport->write(HCI_ACL, acl, length + ACL_HEADER);
}

void le_receive_data(LeLink *link, struct LeReceive *packet)
{
    unsigned llid = (packet->header >> LE_LLID_SHIFT) & 3;
    if (llid == FIRST || llid == CONTINUATION)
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
