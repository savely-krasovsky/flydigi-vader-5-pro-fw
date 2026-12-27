#include "bluetooth/radio_test.h"
#include "system/interrupt.h"

/* BR23 places ACL admission and TX frame programming together in
 * Classic RF code. Both use local calls to the packet type writer. */
#pragma code_seg(".text.classic_rf_code.tx")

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
