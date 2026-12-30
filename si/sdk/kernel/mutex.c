#include "kernel/mutex.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/task.h"
#include <stddef.h>

KERNEL_RAM(core) int os_mutex_pend(Mutex *mutex, int timeout)
{
    if (interrupt_active() || interrupt_masked())
        return WAIT_IN_INTERRUPT;

    unsigned ticks = timeout ? (unsigned)timeout : UINT32_MAX;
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

KERNEL_RAM(core) int os_mutex_post(Mutex *mutex)
{
    if (interrupt_active() || interrupt_masked())
        return WAIT_IN_INTERRUPT;
    critical_enter();
    bool release = mutex->holder == task_current() && !--mutex->recursion;
    local_irq_enable();
    if (release)
        queue_send(mutex, NULL);
    return WAIT_OK;
}

KERNEL_RAM(core) int os_mutex_create(Mutex *mutex)
{
    Queue *queue = queue_init(1, 0, NULL, mutex, QUEUE_MUTEX);
    if (queue) {
        queue->head = NULL;
        queue->holder = NULL;
        queue->recursion = 0;
        queue_send(queue, NULL);
    }
    return WAIT_OK;
}
