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

WaitResult mutex_lock(Mutex *mutex, unsigned ticks)
{
    if (interrupt_active() || interrupt_masked())
        return WAIT_IN_INTERRUPT;

    critical_enter();
    bool acquired = mutex->holder == task_current();
    if (!acquired) {
        interrupt_unlock();
        acquired = queue_receive(mutex, NULL, ticks ? ticks : UINT32_MAX, false);
        critical_enter();
    }
    if (acquired)
        mutex->recursion++;
    interrupt_unlock();
    return acquired ? WAIT_OK : WAIT_TIMEOUT;
}

void mutex_unlock(Mutex *mutex)
{
    if (interrupt_active() || interrupt_masked())
        return;
    critical_enter();
    if (mutex->holder != task_current()) {
        interrupt_unlock();
        return;
    }
    unsigned depth = --mutex->recursion;
    interrupt_unlock();
    if (!depth)
        queue_send(mutex, NULL);
}
