#include "bluetooth/baseband.h"
#include "system/interrupt.h"

void radio_link_control(RadioFrame *frame, unsigned slot, unsigned type)
{
    enum { PRESERVE = 0x80b0, TX_ENABLE = 1 << 14 };
    frame->link_control[slot] = (frame->link_control[slot] & PRESERVE) | TX_ENABLE | type;
}

static void clear_test_data(RadioLink *link, RadioFrame *frame)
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
        transmit_release(TRANSMIT_FROM_QUEUE(entry));
        entry = next;
    }
    radio_link_control(frame, 0, 0);
    radio_link_control(frame, 1, 0);
    interrupt_unlock();
}

void radio_enqueue(RadioLink *link, TransmitPacket *packet)
{
    interrupt_lock();
    RadioFrame *frame = link ? link->frame : NULL;
    if (!frame) {
        transmit_release(packet);
    } else if (packet) {
        if (packet->llid == ACL_CONTROL && link->test)
            clear_test_data(link, frame);
        if (packet->llid == ACL_CONTROL)
            radio_queue_add(&packet->queue, &link->control);
        else
            radio_queue_add(&packet->queue, &link->user);
    }
    interrupt_unlock();
}
