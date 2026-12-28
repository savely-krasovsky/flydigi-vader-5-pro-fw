#include "bluetooth/bulk.h"
#include "bluetooth/bulk_pool.h"
#include "bluetooth/format.h"
#include "kernel/buffer_geometry.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "kernel/trace.h"
#include <string.h>

TransmitPacket *transmit_front(ListHead *queue)
{
    if (queue->next == queue)
        return NULL;
    return TRANSMIT_FROM_QUEUE(queue->next);
}

void transmit_shrink(TransmitPacket *packet, unsigned length)
{
    buffer_shrink(packet, length + sizeof *packet);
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

unsigned receive_capacity(unsigned size)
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

enum {
    LMP_POWER = 1 << 0,
    LMP_TEST = 1 << 1,
    LMP_UNSNIFF = 1 << 2,
    LMP_PAUSE = 1 << 3,
    LMP_AFH = 1 << 4,
    LMP_ENCRYPTION_CHANGE = 1 << 2,
    DM1 = 3,
};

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

/* Prefix letters describe actions at the radio boundary. Remaining
 * fields describe the payload using the controller's HCI encoder. */
void lmp_format_packet(TransmitPacket *packet, const char *format, va_list args)
{
    for (;; ++format) {
        switch ((uint8_t)*format) {
            case 'e':
                packet->encryption_before = va_arg(args, int) | LMP_ENCRYPTION_CHANGE;
                break;
            case 'E':
                packet->encryption_after = va_arg(args, int) | LMP_ENCRYPTION_CHANGE;
                break;
            case 'v':
                packet->event_before = va_arg(args, int);
                break;
            case 'V':
                packet->event_after = va_arg(args, int);
                break;
            case 'M':
                packet->max_slots_after = va_arg(args, int);
                break;
            case 'P':
                packet->actions |= LMP_POWER;
                break;
            case 'D':
                packet->actions |= LMP_TEST;
                break;
            case 'S':
                packet->actions |= LMP_UNSNIFF;
                break;
            case 'G':
                packet->actions |= LMP_PAUSE;
                break;
            case 'A':
                packet->actions |= LMP_AFH;
                break;
            default:
                packet->llid = ACL_CONTROL;
                packet->packet_type = DM1;
                packet->length = packet_encode(packet->data, format, args);
                return;
        }
    }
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
