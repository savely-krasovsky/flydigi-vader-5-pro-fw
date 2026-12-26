#include "bluetooth/acl_receive.h"
#include "bluetooth/transport.h"
#include "system/interrupt.h"
#include "system/task_timer.h"
#include <string.h>

enum { L2CAP_HEADER = 4, ACL_TIMEOUT_MS = 10000 };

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

void radio_release_packet(ReceivePacket *packet)
{
    if (packet)
        receive_release(packet);
    interrupt_lock();
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *link = (RadioLink *)item;
        if (link->frame && !link->rx_blocked && !link->test)
            radio_drain_rx(link, 0);
    }
    interrupt_unlock();
}

/* The host takes one packet at a time. Audio packets may still have a
 * second consumer and stay on the queue until released by that path. */
void lmp_resume_acl(LmpConnection *connection)
{
    interrupt_lock();
    ListHead *queue = &connection->pending_acl;
    for (ListHead *item = queue->next, *next; item != queue; item = next) {
        next = item->next;
        ReceivePacket *packet = (ReceivePacket *)item;
        if (packet->discard) {
            list_join(next, item->previous);
            radio_release_packet(packet);
        } else if (!packet->sent) {
            packet->sent = 1;
            interrupt_unlock();
            transport_send(HCI_ACL, packet->hci, (uint16_t)(packet->length + sizeof packet->hci));
            interrupt_lock();
            list_join(item->next, item->previous);
            break;
        }
    }
    interrupt_unlock();
}

static unsigned frame_size(const ReceivePacket *packet)
{
    return (packet->data[0] | packet->data[1] << 8) + L2CAP_HEADER;
}

static ReceivePacket *assemble(LmpConnection *connection, ReceivePacket *packet)
{
    ReceivePacket *first = connection->fragment;
    if (packet->llid == ACL_START) {
        if (first) {
            radio_release_packet(first);
            connection->fragment = NULL;
        }
        if (packet->length >= frame_size(packet))
            return packet;
        connection->fragment = packet;
        return NULL;
    }
    if (!first) {
        radio_release_packet(packet);
        return NULL;
    }
    unsigned size = frame_size(first);
    if (first->length + packet->length > size) {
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
    packet->hci[0] = connection->handle;
    packet->hci[1] = (connection->handle >> 8) | (packet->llid == ACL_CONTINUATION ? 0x10 : 0x20);
    packet->hci[2] = packet->length;
    packet->hci[3] = packet->length >> 8;
    uint16_t channel = packet->data[2] | packet->data[3] << 8;
    interrupt_lock();
    if (channel == connection->audio_channel && connection->audio_open) {
        packet->audio = 1;
        packet->hold = 1;
        packet->sent = 1;
        semaphore_post(connection->audio_ready);
    }
    list_insert_tail(&packet->queue, &connection->pending_acl);
    interrupt_unlock();
    lmp_resume_acl(connection);
}

void lmp_receive(LmpConnection *connection)
{
    if (!connection || !connection->link)
        return;

    connection->busy = 1;
    for (;;) {
        ListHead *queue = &connection->link->received;
        interrupt_lock();
        ListHead *item = queue->next;
        if (item == queue) {
            interrupt_unlock();
            break;
        }
        list_join(item->next, item->previous);
        interrupt_unlock();

        ReceivePacket *packet = (ReceivePacket *)item;
        if (connection->timer)
            timer_modify(connection->timer, ACL_TIMEOUT_MS);
        if (packet->llid == ACL_CONTROL) {
            LmpRequest request = {.opcode = 0};
            lmp_process(connection, packet, &request);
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
