#include "system/semaphore.h"
#include "system/interrupt.h"
#include "system/scheduler.h"

void semaphore_create(Semaphore *sem, unsigned count)
{
    Queue *queue = queue_init(UINT8_MAX, 0, NULL, sem, QUEUE_COUNTING);
    if (queue)
        queue->count = count;
}

WaitResult semaphore_wait(Semaphore *sem, unsigned ticks)
{
    if (interrupt_active())
        return WAIT_IN_INTERRUPT;
    return queue_receive(sem, NULL, ticks ? ticks : UINT32_MAX, false) ? WAIT_OK : WAIT_TIMEOUT;
}
