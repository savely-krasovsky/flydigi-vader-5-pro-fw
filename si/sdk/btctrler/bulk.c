#include "btctrler/bulk.h"
#include "btctrler/bulk_pool.h"
#include "btctrler/format.h"
#include "btctrler/packet_type.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "system/generic/lbuf.h"
#include <string.h>

TransmitPacket *transmit_front(ListHead *queue)
{
    if (queue->next == queue)
        return NULL;
    return TRANSMIT_FROM_QUEUE(queue->next);
}

void transmit_shrink(TransmitPacket *packet, unsigned length)
{
    lbuf_realloc(packet, (int)(length + sizeof *packet));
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
    ReceivePacket *packet = lbuf_alloc(rx_pool(), size + sizeof *packet);
    if (!packet)
        return NULL;
    memset(packet, 0, sizeof *packet);
    packet->link = link;
    quota->used = (int16_t)(quota->used + lbuf_real_size(packet));
    return packet;
}

void receive_release(ReceivePacket *packet)
{
    LinkQuota *quota = &acl_rx_quotas[packet->link];
    lbuf_free_check(packet, (uintptr_t)__builtin_return_address(0));
    quota->used = (int16_t)(quota->used - lbuf_real_size(packet));
    if (quota->used <= 0)
        quota->used = 0;
    lbuf_free(packet);
}

void receive_enqueue(ListHead *queue, ReceivePacket *packet)
{
    local_irq_disable();
    list_insert_tail(&packet->queue, queue);
    local_irq_enable();
}

unsigned receive_capacity(unsigned size)
{
    return lbuf_avaliable(rx_pool(), (int)size);
}

unsigned receive_available(unsigned link, unsigned size)
{
    LinkQuota *quota = &acl_rx_quotas[link];
    int space = 0;
    int packet = (int)(size + sizeof(ReceivePacket));
    if (quota->percent) {
        space = rx_bytes() * quota->percent / 100 - quota->used;
        if (space <= packet + packet / 2)
            return 0;
    }
    int available = (int)(receive_capacity(packet) * size);
    if (space && available >= space)
        available = (space / packet) * packet;
    return available;
}

TransmitPacket *transmit_alloc(unsigned size)
{
    TransmitPacket *packet;
    while (!(packet = lbuf_alloc(tx_pool(), sizeof *packet + size)))
        semaphore_wait(&acl_tx_ready, 0);
    packet->offset = 0;
    packet->encryption_before = 0;
    packet->encryption_after = 0;
    packet->event_before = 0;
    packet->event_after = 0;
    uint8_t actions = packet->actions;
    packet->max_slots_after = 0;
    packet->actions = actions & ~LMP_ACTIONS;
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
                packet->encryption_before = va_arg(args, int) | ENCRYPT_CHANGE;
                break;
            case 'E':
                packet->encryption_after = va_arg(args, int) | ENCRYPT_CHANGE;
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
                packet->packet_type = PACKET_DM1;
                packet->length = packet_encode(packet->data, format, args);
                return;
        }
    }
}

void transmit_release(TransmitPacket *packet)
{
    lbuf_free_check(packet, (uintptr_t)__builtin_return_address(0));
    local_irq_disable();
    list_unlink(&packet->queue);
    local_irq_enable();
    lbuf_free(packet);
    semaphore_post(&acl_tx_ready);
}
