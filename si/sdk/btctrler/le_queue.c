#include "sdk/btctrler/le_queue.h"
#include "sdk/btctrler/packet_pool.h"
#include "kernel/interrupt.h"
#include <stddef.h>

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

void le_unlink(ListHead *entry)
{
    ListHead *previous = entry->previous, *next = entry->next;
    next->previous = previous;
    previous->next = next;
    entry->next = entry;
    entry->previous = entry;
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
        /* The packet pool may reuse the link of a released packet. */
        ListHead *next = first->next;
        le_unlink(first);
        packet_release(first);
        first = next;
    }
}
