#include "bluetooth/le_link.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/le_rx.h"
#include "bluetooth/transport.h"

#pragma bss_seg(".ble_ll_bss")
uint8_t le_accept_count;

enum { HANDLE_BITS = 0xfff };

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
    if (packet->llid == LE_ACL_CONTINUATION)
        acl[1] = (link->handle >> 8) | (LE_ACL_CONTINUATION << 4);
    else if (packet->llid == LE_ACL_FIRST)
        acl[1] = (link->handle >> 8) | (LE_ACL_FIRST << 4);
    acl[2] = length;
    acl[3] = 0;
    hci_transport->write(HCI_ACL, acl, length + LE_ACL_HEADER);
}

void le_receive_data(LeLink *link, struct LeReceive *packet)
{
    switch (packet->llid) {
        case 0:
            break;
        case LE_ACL_CONTINUATION:
        case LE_ACL_FIRST:
            le_deliver_acl(link, packet);
            break;
        case LE_CONTROL_LLID:
            if (le_central_control)
                le_central_control(link, packet);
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
