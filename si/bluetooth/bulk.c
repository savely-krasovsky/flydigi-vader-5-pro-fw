#include "bluetooth/bulk_pool.h"
#include "system/buffer_geometry.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include <string.h>

TransmitPacket *transmit_front(ListHead *queue)
{
    if (queue->next == queue)
        return NULL;
    return TRANSMIT_FROM_QUEUE(queue->next);
}

TransmitPacket *transmit_alloc(unsigned size)
{
    TransmitPacket *packet;
    while (!(packet = buffer_alloc(tx_pool(), sizeof *packet + size)))
        semaphore_wait(&acl_tx_ready, 0);
    packet->offset = 0;
    packet->encryption_before = 0;
    packet->encryption_after = 0;
    packet->event_before = 0;
    packet->event_after = 0;
    uint8_t actions = packet->actions;
    packet->max_slots_after = 0;
    packet->actions = actions & 0xe0;
    packet->queue.next = &packet->queue;
    packet->queue.previous = &packet->queue;
    return packet;
}

void transmit_shrink(TransmitPacket *packet, unsigned length)
{
    buffer_shrink(packet, length + sizeof *packet);
}

void transmit_release(TransmitPacket *packet)
{
    trace_caller();
    buffer_check(packet);
    interrupt_lock();
    list_unlink(&packet->queue);
    interrupt_unlock();
    buffer_release(packet);
    semaphore_post(&acl_tx_ready);
}

void receive_limit(int link, uint8_t percent)
{
    if (link >= BR_EDR_LINKS) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    acl_rx_quotas[link].percent = percent;
}

ReceivePacket *receive_alloc(unsigned link, unsigned size)
{
    LinkQuota *quota = &acl_rx_quotas[link];
    if (quota->percent && quota->used >= rx_bytes() * quota->percent / 100)
        return NULL;
    ReceivePacket *packet = buffer_alloc(rx_pool(), size + sizeof *packet);
    if (!packet)
        return NULL;
    memset(packet, 0, sizeof *packet);
    packet->link = link;
    quota->used += buffer_size(packet);
    return packet;
}

void receive_release(ReceivePacket *packet)
{
    LinkQuota *quota = &acl_rx_quotas[packet->link];
    trace_caller();
    buffer_check(packet);
    quota->used -= buffer_size(packet);
    if (quota->used <= 0)
        quota->used = 0;
    buffer_release(packet);
}

void receive_enqueue(ListHead *queue, ReceivePacket *packet)
{
    interrupt_lock();
    list_insert_tail(&packet->queue, queue);
    interrupt_unlock();
}

BUFFER_QUERY_CODE unsigned receive_capacity(unsigned size)
{
    return buffer_count_packets(rx_pool(), size);
}

unsigned receive_available(unsigned link, unsigned size)
{
    LinkQuota *quota = &acl_rx_quotas[link];
    int space = 0;
    int packet = size + sizeof(ReceivePacket);
    if (quota->percent) {
        space = rx_bytes() * quota->percent / 100 - quota->used;
        if (space <= packet + packet / 2)
            return 0;
    }
    int available = receive_capacity(packet) * size;
    if (space && available >= space)
        available = (space / packet) * packet;
    return available;
}
