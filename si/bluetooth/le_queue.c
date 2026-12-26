#include "bluetooth/le_queue.h"
#include "bluetooth/packet_pool.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "system/interrupt.h"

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

void le_queue_push(ListHead *queue, ListHead *entry)
{
    critical_enter();
    list_insert_tail(entry, queue);
    interrupt_unlock();
}

void le_set_flag(volatile unsigned *flag, unsigned value)
{
    critical_enter();
    *flag = value;
    interrupt_unlock();
}

/* Dequeue uses a short call to detach the first DMA descriptor. */
#pragma code_seg(".text.le.queue")
static ListHead *le_unlink(ListHead *entry)
{
    ListHead *previous = entry->previous, *next = entry->next;
    next->previous = previous;
    previous->next = next;
    entry->next = entry;
    entry->previous = entry;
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

#pragma code_seg()

void le_queue_clear(ListHead *queue)
{
    ListHead *first = queue->next;
    while (first != queue) {
        ListHead *next = first->next;
        packet_release(le_unlink(first));
        first = next;
    }
}
