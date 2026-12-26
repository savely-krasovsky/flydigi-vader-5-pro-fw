#include "bluetooth/le_queue.h"
#include "bluetooth/le_radio.h"
#include "bluetooth/packet_pool.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include <string.h>

void le_dma_init(void)
{
    memset((void *)le_exchange.instances, 0, sizeof le_exchange.instances);
    controller.le_rx = packet_pool_init(le_exchange.receive_pool, sizeof le_exchange.receive_pool);
    controller.le_tx =
        packet_pool_init(le_exchange.transmit_pool, sizeof le_exchange.transmit_pool);
}

void *le_dma_alloc(bool transmit, unsigned size)
{
    PacketPool *pool = transmit ? controller.le_tx : controller.le_rx;
    if (!pool) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return packet_alloc(pool, size);
}

void le_dma_release(void *data)
{
    packet_release(data);
}

void le_queue_push(ListHead *queue, ListHead *entry)
{
    critical_enter();
    list_add_tail(entry, queue);
    interrupt_unlock();
}

void le_set_flag(volatile unsigned *flag, unsigned value)
{
    critical_enter();
    *flag = value;
    interrupt_unlock();
}

static ListHead *le_unlink(ListHead *entry)
{
    entry->next->previous = entry->previous;
    entry->previous->next = entry->next;
    entry->next = entry->previous = entry;
    return entry;
}

ListHead *le_queue_pop(ListHead *queue)
{
    ListHead *first = queue->next;
    if (first == queue)
        return NULL;
    critical_enter();
    le_unlink(first);
    interrupt_unlock();
    return first;
}

void le_queue_clear(ListHead *queue)
{
    ListHead *first = queue->next;
    while (first != queue) {
        ListHead *next = first->next;
        packet_release(le_unlink(first));
        first = next;
    }
}
