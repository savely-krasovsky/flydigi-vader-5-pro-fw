#include "bluetooth/radio_test.h"
#include "kernel/interrupt.h"

void radio_link_control(RadioFrame *frame, unsigned slot, unsigned type)
{
    enum { PRESERVE = 0x80b0, TX_ENABLE = 1 << 14 };
    frame->link_control[slot] = (frame->link_control[slot] & PRESERVE) | TX_ENABLE | type;
}

void radio_enqueue(RadioLink *link, TransmitPacket *packet)
{
    interrupt_lock();
    if (!link || !link->frame) {
        transmit_release(packet);
    } else if (packet) {
        if (packet->llid == ACL_CONTROL)
            radio_clear_test_data(link);
        if (packet->llid == ACL_CONTROL)
            radio_queue_add(&packet->queue, &link->control);
        else
            radio_queue_add(&packet->queue, &link->user);
    }
    interrupt_unlock();
}
