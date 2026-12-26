#include "system/semaphore.h"

void semaphore_create(Semaphore *sem, unsigned count)
{
    Queue *queue = queue_init(UINT8_MAX, 0, NULL, sem, QUEUE_COUNTING);
    if (queue)
        queue->count = count;
}
