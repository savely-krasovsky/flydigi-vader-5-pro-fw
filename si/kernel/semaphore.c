#include "kernel/semaphore.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"

KERNEL_RAM(core) void semaphore_create(Semaphore *sem, unsigned count)
{
    Queue *queue = queue_init(UINT8_MAX, 0, NULL, sem, QUEUE_COUNTING);
    if (queue)
        queue->count = count;
}

KERNEL_RAM(core) WaitResult semaphore_wait(Semaphore *sem, unsigned ticks)
{
    if (interrupt_active())
        return WAIT_IN_INTERRUPT;
    if (!ticks)
        ticks = UINT32_MAX;
    return queue_receive(sem, NULL, ticks, false) == QUEUE_RECEIVED ? WAIT_OK : WAIT_TIMEOUT;
}
