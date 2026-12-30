#include "btctrler/acl_receive.h"
#include "btstack/channels.h"
#include "btctrler/controller_port.h"
#include "btctrler/radio_rx.h"
#include "btctrler/radio_test_rx.h"
#include "btctrler/role_rx.h"
#include "btctrler/rx_banks.h"
#include "btctrler/transport.h"
#include "kernel/interrupt.h"
#include "kernel/task_timer.h"
#include <string.h>

enum { ACL_TIMEOUT_MS = 10000 };

/* The packet boundary flags in the high byte of the handle. */
enum { HCI_ACL_CONTINUATION = 0x10 };

/* RadioLink.link_flags: the receive banks are being drained. */
enum { LINK_RX_BUSY = 1 << 1 };

void lmp_process(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command)
{
    if (!connection->role_handler)
        return;
    while (connection->role_handler(connection, packet, command)) {
    }
}

/* The host takes one packet at a time. Audio packets may still have a
 * second consumer and stay on the queue until released by that path. */
void lmp_resume_acl(LmpConnection *connection)
{
    local_irq_disable();
    for (ListHead *item = connection->pending_acl.next, *next; item != &connection->pending_acl;
         item = next) {
        next = item->next;
        ReceivePacket *packet = (ReceivePacket *)item;
        if (packet->discard) {
            list_join(next, item->previous);
            radio_release_packet(packet);
        } else if (!packet->sent) {
            packet->sent = 1;
            local_irq_enable();
            transport_send(HCI_ACL_DATA_PACKET, packet->hci,
                           (uint16_t)(packet->length + sizeof packet->hci));
            local_irq_disable();
            list_join(item->next, item->previous);
            break;
        }
    }
    local_irq_enable();
}

/* The first ACL fragment starts with the little-endian L2CAP payload length. */
#define L2CAP_FRAME_SIZE(packet) (((packet)->data[0] | (packet)->data[1] << 8) + L2CAP_HEADER)

static ReceivePacket *assemble(LmpConnection *connection, ReceivePacket *packet)
{
    ReceivePacket *first = connection->fragment;
    if (packet->llid == ACL_START) {
        if (first) {
            radio_release_packet(first);
            connection->fragment = NULL;
        }
        if (packet->length >= L2CAP_FRAME_SIZE(packet))
            return packet;
        connection->fragment = packet;
        return NULL;
    }
    if (!first) {
        radio_release_packet(packet);
        return NULL;
    }
    unsigned size = L2CAP_FRAME_SIZE(first);
    if (packet->length + first->length > size) {
        radio_release_packet(first);
        connection->fragment = NULL;
        radio_release_packet(packet);
        return NULL;
    }
    memcpy(first->data + first->length, packet->data, packet->length);
    first->length += packet->length;
    radio_release_packet(packet);
    if (first->length < size)
        return NULL;
    connection->fragment = NULL;
    return first;
}

static void deliver(LmpConnection *connection, ReceivePacket *packet)
{
    const uint8_t *handle = (const uint8_t *)&connection->handle;
    packet->hci[0] = handle[0];
    packet->hci[1] =
        handle[1] | (packet->llid == ACL_CONTINUATION ? HCI_ACL_CONTINUATION : HCI_ACL_FIRST);
    packet->hci[2] = packet->length;
    packet->hci[3] = packet->length >> 8;
    uint16_t channel = packet->data[2] | packet->data[3] << 8;
    local_irq_disable();
    if (channel == connection->audio_channel && connection->audio_open) {
        packet->audio = 1;
        packet->hold = 1;
        packet->sent = 1;
        semaphore_post(connection->audio_ready);
    }
    list_insert_tail(&packet->queue, &connection->pending_acl);
    local_irq_enable();
    lmp_resume_acl(connection);
}

/* The radio can hand off the link when the LMP connection becomes busy.
 * Snapshot its current queue before locking, once per dequeue. */
static ReceivePacket *next_received(const volatile LmpConnection *connection)
{
    ListHead *queue = &connection->link->received;
    local_irq_disable();
    ListHead *item = queue->next;
    if (item == queue) {
        local_irq_enable();
        return NULL;
    }
    ListHead *previous = item->previous;
    list_connect(item->next, previous);
    local_irq_enable();
    return (ReceivePacket *)item;
}

void lmp_receive(LmpConnection *connection)
{
    uint32_t command = 0;
    if (!connection || !connection->link)
        return;

    connection->busy = 1;
    for (;;) {
        ReceivePacket *packet = next_received(connection);
        if (!packet)
            break;
        if (connection->timer)
            timer_modify(connection->timer, ACL_TIMEOUT_MS);
        if (packet->llid == ACL_CONTROL) {
            lmp_process(connection, packet, &command);
            radio_release_packet(packet);
        } else if (connection->link->discard_acl) {
            radio_release_packet(packet);
        } else {
            ReceivePacket *message = assemble(connection, packet);
            if (message)
                deliver(connection, message);
        }
    }
    connection->busy = 0;
}

void radio_release_packet(ReceivePacket *packet)
{
    if (packet)
        receive_release(packet);
    local_irq_disable();
    FOR_EACH_RADIO_LINK(link)
    {
        if (link->frame && !link->rx_blocked && !link->test)
            radio_drain_rx(link, 0);
    }
    local_irq_enable();
}

volatile uint8_t classic_rx_resumed;

/* The HCI header is embedded in the receive packet. Only the radio
 * interrupt may restart a blocked receive slot after the host lets go. */
void classic_release_acl(uint8_t *data)
{
    if (!data)
        return;
    local_irq_disable();
    receive_release((ReceivePacket *)(data - offsetof(ReceivePacket, hci)));
    local_irq_enable();
    classic_rx_resumed = 1;
}

void radio_block_rx(RadioLink *link)
{
    link->rx_blocked = 1;
}

void radio_resume_rx(RadioLink *link)
{
    local_irq_disable();
    link->rx_blocked = 0;
    if (!link->test)
        radio_drain_rx(link, 0);
    local_irq_enable();
}

/* The host may resume an ACL drain while the radio is active. Take a
 * stable pair of RX controls under the interrupt lock, then run packet
 * processing with interrupts restored. */
void radio_drain_rx(RadioLink *link, unsigned slot)
{
    RadioFrame *frame = link->frame;
    if (link->link_flags & LINK_RX_BUSY)
        return;
    link->link_flags |= LINK_RX_BUSY;
    local_irq_disable();
    unsigned first = frame->rx_toggle & 1;
    RadioRxSnapshot ready = radio_rx_snapshot(frame);
    if (first != (frame->rx_toggle & 1)) {
        link->link_flags &= ~LINK_RX_BUSY;
        local_irq_enable();
        return;
    }
    local_irq_enable();
    radio_process_rx(link, frame, first, &ready, slot);
    link->link_flags &= ~LINK_RX_BUSY;
}

void radio_receive_frame(RadioFrame *frame)
{
    FOR_EACH_RADIO_LINK(link)
    {
        if (link->frame != frame)
            continue;
        if (link->role_switch)
            radio_role_received(frame, link);
        else if (link->test)
            radio_test_receive(link);
        else
            radio_drain_rx(link, 1);
    }
}
