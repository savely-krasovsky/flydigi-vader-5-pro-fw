#include "bluetooth/baseband.h"
#include "bluetooth/exchange.h"
#include "bluetooth/access_code.h"
#include "system/interrupt.h"

void radio_link_control(RadioFrame *frame, unsigned slot, unsigned type)
{
    enum { PRESERVE = 0x80b0, TX_ENABLE = 1 << 14 };
    frame->link_control[slot] = (frame->link_control[slot] & PRESERVE) | TX_ENABLE | type;
}

void radio_tx_prepare(RadioFrame *frame, unsigned slot, const void *payload, unsigned length,
                      unsigned llid, unsigned type)
{
    radio_tx_pointer(frame, slot, payload);
    frame->tx_header[slot] = (length << 3) | 4 | llid;
    radio_link_control(frame, slot, type);
}

void radio_tx_clear(RadioFrame *frame, unsigned slot)
{
    if (slot)
        frame->tx_control[1] &= ~1u;
    else
        frame->tx_control[0] &= ~1u;
}

static void clear_test_data(RadioLink *link)
{
    interrupt_lock();
    if (link->tx[0]) {
        transmit_release(link->tx[0]);
        if (link->tx[1] == link->tx[0])
            link->tx[1] = NULL;
        link->tx[0] = NULL;
    }
    if (link->tx[1])
        transmit_release(link->tx[1]);
    link->tx[1] = NULL;

    ListHead *entry = link->user.next;
    while (entry != &link->user) {
        ListHead *next = entry->next;
        transmit_release((TransmitPacket *)((uint8_t *)entry - offsetof(TransmitPacket, queue)));
        entry = next;
    }
    radio_link_control(link->frame, 0, 0);
    radio_link_control(link->frame, 1, 0);
    interrupt_unlock();
}

void radio_enqueue(RadioLink *link, TransmitPacket *packet)
{
    interrupt_lock();
    if (!link || !link->frame) {
        transmit_release(packet);
    } else if (packet) {
        if (packet->llid == ACL_CONTROL && link->test)
            clear_test_data(link);
        ListHead *queue = packet->llid == ACL_CONTROL ? &link->control : &link->user;
        radio_queue_add(&packet->queue, queue);
    }
    interrupt_unlock();
}

Baseband baseband;
struct PageScan *page_scan;
struct InquiryScan *inquiry_scan;
struct Page *page;
struct Inquiry *inquiry;
struct RandomPage *random_page;

int classic_all_sniff(void)
{
    enum { SNIFF = 1 << 1 };
    if (page || inquiry)
        return 0;
    uint8_t active = 0, sleeping = 0;
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (!link->frame)
            continue;
        sleeping += !!(link->mode_flags & SNIFF);
        ++active;
    }
    return active == sleeping && active;
}

unsigned radio_allocate_address(void)
{
    for (int address = 1; address <= 7; ++address) {
        if (!(baseband.addresses & (1 << address))) {
            baseband.addresses |= 1 << address;
            return address;
        }
    }
    /* The controller increments the entire mask on exhaustion. */
    return baseband.addresses++;
}

void radio_link_enable(RadioFrame *frame, unsigned bank, bool enable)
{
    enum { ENABLE = 1 << 14 };
    uint16_t control = frame->link_control[bank];
    frame->link_control[bank] = enable ? control | ENABLE : control & ~ENABLE;
}

void radio_enable_rx(RadioFrame *frame, unsigned bank)
{
    frame->rx_control[bank != 0] &= ~1u;
    radio_link_enable(frame, bank, true);
}

/* The baseband maintains separate lists for live links and for the
 * packets owned by the radio. Callers hold the controller lock. */
void radio_queue_add(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
}

void radio_queue_join(ListHead *next, ListHead *previous)
{
    list_connect(next, previous);
}

void radio_queue_detach(ListHead *entry)
{
    list_unlink(entry);
}
