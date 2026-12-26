#include "system/context.h"
#include "system/mutex.h"
#include "system/interrupt.h"
#include "system/task.h"

KERNEL_RAM(queue_init) void mutex_create(Mutex *mutex)
{
    Queue *queue = queue_init(1, 0, NULL, mutex, QUEUE_MUTEX);
    if (queue) {
        queue->head = NULL;
        queue->holder = NULL;
        queue->recursion = 0;
        queue_send(queue, NULL);
    }
}

KERNEL_RAM(mutex) WaitResult mutex_lock(Mutex *mutex, unsigned ticks)
{
    if (interrupt_active() || interrupt_masked())
        return WAIT_IN_INTERRUPT;

    if (!ticks)
        ticks = UINT32_MAX;
    critical_enter();
    int acquired;
    if (mutex->holder == task_current()) {
        acquired = QUEUE_RECEIVED;
    } else {
        interrupt_unlock();
        acquired = queue_receive(mutex, NULL, ticks, false);
        critical_enter();
    }
    if (acquired)
        mutex->recursion++;
    interrupt_unlock();
    return acquired == QUEUE_RECEIVED ? WAIT_OK : WAIT_TIMEOUT;
}

void mutex_unlock(Mutex *mutex)
{
    if (interrupt_active() || interrupt_masked())
        return;
    critical_enter();
    if (mutex->holder == task_current() && --mutex->recursion == 0) {
        interrupt_unlock();
        queue_send(mutex, NULL);
        return;
    }
    interrupt_unlock();
}
