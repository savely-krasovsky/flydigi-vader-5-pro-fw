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

void semaphore_post(Semaphore *sem)
{
    if (!interrupt_active()) {
        queue_send(sem, NULL);
        return;
    }

    critical_enter();
    if (sem->count < sem->capacity) {
        int lock = sem->write_lock;
        sem->count++;
        if (lock != QUEUE_UNLOCKED)
            sem->write_lock = lock + 1;
        else if (sem->receivers.count)
            scheduler_wake(&sem->receivers);
    }
    interrupt_unlock();
    scheduler_yield();
}
