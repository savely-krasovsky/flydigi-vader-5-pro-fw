#include "system/os/os_api.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"

KERNEL_RAM(core) int os_mutex_pend(OS_MUTEX *mutex, int timeout)
{
    if (interrupt_active() || interrupt_masked())
        return OS_ERR_PEND_ISR;

    TickType_t ticks = timeout ? (TickType_t)timeout : portMAX_DELAY;
    return xSemaphoreTakeRecursive(mutex, ticks) == pdPASS ? OS_NO_ERR : OS_TIMEOUT;
}

KERNEL_RAM(core) int os_mutex_post(OS_MUTEX *mutex)
{
    if (interrupt_active() || interrupt_masked())
        return OS_ERR_PEND_ISR;
    xSemaphoreGiveRecursive(mutex);
    return OS_NO_ERR;
}

KERNEL_RAM(core) int os_mutex_create(OS_MUTEX *mutex)
{
    xSemaphoreCreateMutexStatic(mutex);
    return OS_NO_ERR;
}
