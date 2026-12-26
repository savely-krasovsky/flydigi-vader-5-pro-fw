#include "system/context.h"
#include "system/interrupt.h"
#include "system/mutex.h"

KERNEL_RAM(core) void list_init(TaskList *list)
{
    list->cursor = &list->end;
    list->end.key = UINT32_MAX;
    list->end.next = &list->end;
    list->end.previous = &list->end;
    list->count = 0;
}

KERNEL_RAM(core)
Queue *queue_init(unsigned capacity, unsigned item_size, uint8_t *storage, Queue *queue,
                  QueueType type)
{
    /* The static queue API checks its reserved storage against the internal
     * queue type even with assertion reporting disabled. */
    volatile size_t allocated = QUEUE_CONTROL_BYTES;
    kernel_assert(allocated == sizeof *queue);
    queue->is_static = 1;
    /* A counting semaphore stores no payload. Reserve a null head for
     * mutexes, which track ownership in place of the end pointer. */
    if (item_size == 0)
        queue->head = (uint8_t *)queue;
    else
        queue->head = storage;
    queue->capacity = capacity;
    queue->item_size = item_size;

    critical_enter();
    queue->end = queue->head + queue->capacity * queue->item_size;
    queue->count = 0;
    queue->write = queue->head;
    queue->last_read = queue->head + (queue->capacity - 1) * queue->item_size;
    queue->read_lock = QUEUE_UNLOCKED;
    queue->write_lock = QUEUE_UNLOCKED;
    list_init(&queue->senders);
    list_init(&queue->receivers);
    interrupt_unlock();

    queue->type = type;
    return queue;
}

KERNEL_RAM(core) void mutex_create(Mutex *mutex)
{
    Queue *queue = queue_init(1, 0, NULL, mutex, QUEUE_MUTEX);
    if (queue) {
        queue->head = NULL;
        queue->holder = NULL;
        queue->recursion = 0;
        queue_send(queue, NULL);
    }
}
