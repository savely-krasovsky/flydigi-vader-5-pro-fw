#include "kernel/semaphore.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/queue_irq.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"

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

/* An interrupt changes the count directly, as there is no item to store. */
KERNEL_RAM(core) void semaphore_post(Semaphore *sem)
{
    if (!interrupt_active()) {
        queue_send(sem, NULL);
        return;
    }

    critical_enter();
    unsigned count = sem->count;
    if (count < sem->capacity) {
        int8_t lock = sem->write_lock;
        sem->count = count + 1;
        if (lock != QUEUE_UNLOCKED)
            sem->write_lock = (int8_t)(lock + 1);
        else if (sem->receivers.count)
            scheduler_wake(&sem->receivers);
    }
    interrupt_unlock();
    PORT_YIELD();
}
