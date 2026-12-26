#include "system/queue.h"
#include "system/interrupt.h"

Queue *queue_init(unsigned capacity, unsigned item_size, uint8_t *storage, Queue *queue,
                  QueueType type)
{
    queue->is_static = 1;
    /* A counting semaphore stores no payload. Reserve a null head for
     * mutexes, which track ownership in place of the end pointer. */
    queue->head = item_size ? storage : (uint8_t *)queue;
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
