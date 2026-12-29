#include "sdk/btctrler/le_link.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/controller_port.h"
#include "sdk/btctrler/le_callbacks.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_connection.h"
#include "sdk/btctrler/le_scheduler.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/le_tx.h"
#include "sdk/btctrler/transport.h"
#include "kernel/assert.h"
#include "kernel/interrupt.h"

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
    unsigned handle = bt_read16(packet, 0) & HANDLE_MASK;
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
    if (packet->llid == LE_ACL_CONTINUATION)
        acl[1] = (link->handle >> 8) | (LE_ACL_CONTINUATION << LE_ACL_FLAGS_SHIFT);
    else if (packet->llid == LE_ACL_FIRST)
        acl[1] = (link->handle >> 8) | (LE_ACL_FIRST << LE_ACL_FLAGS_SHIFT);
    acl[2] = length;
    acl[3] = 0;
    hci_transport->write(HCI_ACL, acl, length + LE_ACL_HEADER);
}

void le_receive_data(LeLink *link, struct LeReceive *packet)
{
    switch (packet->llid) {
        case LE_ACL_CONTINUATION:
        case LE_ACL_FIRST:
            le_deliver_acl(link, packet);
            break;
        case LE_CONTROL_LLID:
            if (le_central_control)
                le_central_control(link, packet);
            break;
        default:
            break;
    }
}

void le_release_acl(uint8_t *acl)
{
    le_dma_release(acl - offsetof(struct LeReceive, acl_header));
}

uint8_t le_instant_passed(uint16_t instant, uint16_t current)
{
    return instant == current || le_event_distance(instant, current) >= LE_EVENT_PAST;
}

void le_send_acl(unsigned handle, const uint8_t *packet, int length)
{
    LeLink *link = le_find(handle);
    if (!link)
        return;
    unsigned continuation = packet[1] & LE_ACL_CONTINUATION << LE_ACL_FLAGS_SHIFT;
    LeTransfer *transfer = le_alloc_checked(sizeof *transfer);
    BR23_ASSERT(transfer);
    transfer->fragments = 0;
    const uint8_t *payload = packet + LE_ACL_HEADER;
    do {
        int limit = link->length.tx;
        uint8_t size = length < limit ? length : limit;
        if (!continuation && !transfer->fragments)
            le_send_data(link->slot, LE_ACL_FIRST, payload, size);
        else
            le_send_data(link->slot, LE_ACL_CONTINUATION, payload, size);
        ++transfer->fragments;
        length -= size;
        payload += size;
    } while (length);
    critical_enter();
    le_add_tail(&transfer->entry, &link->outstanding);
    interrupt_unlock();
}

void le_reset(void)
{
    le_adv_disable();
    if (le_layer.count) {
        ListHead *head = &le_layer.links;
        LIST_FOR_EACH_SAFE(item, head)
        {
            le_close(le_link_from_entry(item));
        }
    }
    if (le_layer.worker.run)
        worker_remove(&le_layer.worker);
    le_radio_stop();
    if (le_layer.events)
        packet_pool_clear(le_layer.events);
    le_start();
}
