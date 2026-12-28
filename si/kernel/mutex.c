#include "kernel/mutex.h"
#include "kernel/scheduler_state.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/scheduler_port.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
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
        interrupt_unlock();
        acquired = queue_receive(mutex, NULL, ticks, false);
        critical_enter();
    }
    if (acquired)
        mutex->recursion++;
    interrupt_unlock();
    return acquired == QUEUE_RECEIVED ? WAIT_OK : WAIT_TIMEOUT;
}

KERNEL_RAM(core) const char *task_current_name(void)
{
    critical_enter();
    Task *task = task_current();
    if (!task)
        READ_CURRENT(task);
    /* Before the first task starts, the second read can also return zero.
     * BR23 then looks up the empty name at address 8 in internal RAM. */
    uintptr_t address = (uintptr_t)task + offsetof(Task, name);
    const char *name = task_name((const char *)address);
    interrupt_unlock();
    return name;
}

KERNEL_RAM(core) void mutex_unlock(Mutex *mutex)
{
    if (interrupt_active() || interrupt_masked())
        return;
    critical_enter();
    bool release = mutex->holder == task_current() && !--mutex->recursion;
    interrupt_unlock();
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
