#include "kernel/mutex.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"

KERNEL_RAM(core) int os_mutex_pend(Mutex *mutex, int timeout)
{
    if (interrupt_active() || interrupt_masked())
        return WAIT_IN_INTERRUPT;

    unsigned ticks = timeout ? (unsigned)timeout : UINT32_MAX;
    return xQueueTakeMutexRecursive(mutex, ticks) == pdPASS ? WAIT_OK : WAIT_TIMEOUT;
}

KERNEL_RAM(core) int os_mutex_post(Mutex *mutex)
{
    if (interrupt_active() || interrupt_masked())
        return WAIT_IN_INTERRUPT;
    xQueueGiveMutexRecursive(mutex);
    return WAIT_OK;
}

KERNEL_RAM(core) int os_mutex_create(Mutex *mutex)
{
    xQueueCreateMutexStatic(queueQUEUE_TYPE_MUTEX, mutex);
    return WAIT_OK;
}
