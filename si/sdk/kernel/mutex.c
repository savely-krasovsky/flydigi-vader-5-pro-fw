#include "kernel/mutex.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/task.h"
#include <stddef.h>

KERNEL_RAM(core) WaitResult mutex_lock(Mutex *mutex, unsigned ticks)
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
        local_irq_enable();
        acquired = queue_receive(mutex, NULL, ticks, false);
        critical_enter();
    }
    if (acquired)
        mutex->recursion++;
    local_irq_enable();
    return acquired == QUEUE_RECEIVED ? WAIT_OK : WAIT_TIMEOUT;
}

KERNEL_RAM(core) void mutex_unlock(Mutex *mutex)
{
    if (interrupt_active() || interrupt_masked())
        return;
    critical_enter();
    bool release = mutex->holder == task_current() && !--mutex->recursion;
    local_irq_enable();
    if (release)
        queue_send(mutex, NULL);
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
