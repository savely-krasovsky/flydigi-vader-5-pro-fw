/* The host may resume an ACL drain while the radio is active. Take a
 * stable pair of RX controls under the interrupt lock, then run packet
 * processing with interrupts restored. */
#include "bluetooth/acl_receive.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_switch.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/rx_banks.h"
#include "system/interrupt.h"

enum { RX_BUSY = 2 };
volatile uint8_t classic_rx_resumed;

/* The HCI header is embedded in the receive packet. Only the radio
 * interrupt may restart a blocked receive slot after the host lets go. */
void classic_release_acl(uint8_t *data)
{
    if (!data)
        return;
    interrupt_lock();
    receive_release((ReceivePacket *)(data - offsetof(ReceivePacket, hci)));
    interrupt_unlock();
    classic_rx_resumed = 1;
}

void radio_block_rx(RadioLink *link)
{
    link->rx_blocked = 1;
}

void radio_resume_rx(RadioLink *link)
{
    interrupt_lock();
    link->rx_blocked = 0;
    if (!link->test)
        radio_drain_rx(link, 0);
    interrupt_unlock();
}

void radio_drain_rx(RadioLink *link, unsigned slot)
{
    RadioFrame *frame = link->frame;
    if (link->link_flags & RX_BUSY)
        return;
    link->link_flags |= RX_BUSY;
    interrupt_lock();
    unsigned first = frame->rx_toggle & 1;
    RadioRxSnapshot ready = radio_rx_snapshot(frame);
    if (first != (frame->rx_toggle & 1)) {
        link->link_flags &= ~RX_BUSY;
        interrupt_unlock();
        return;
    }
    interrupt_unlock();
    radio_process_rx(link, frame, first, &ready, slot);
    link->link_flags &= ~RX_BUSY;
}

#pragma code_seg(".text.classic_rf_code.receive")

void radio_receive_frame(RadioFrame *frame)
{
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (link->frame != frame)
            continue;
        /* Keep the frame slot live for the adjacent role and test lookups. */
        register RadioFrame **slot __asm__("r9") = &link->frame;
        __asm__ volatile("" : : "r"(slot));
        if (link->role_switch)
            radio_role_received(frame, link);
        else if (link->test)
            radio_test_receive(link);
        else
            radio_drain_rx(link, 1);
    }
}
