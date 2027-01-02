#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "system/os/os_api.h"
#include "kernel/scheduler.h"

KERNEL_RAM(core) int os_sem_create(OS_SEM *sem, int count)
{
    UBaseType_t initial = (UBaseType_t)count;
    if (initial <= UINT8_MAX) {
        xSemaphoreCreateCountingStatic(UINT8_MAX, initial, sem);
    } else {
        /* SI accepts an initial count above its post limit. Soundbox asserts
         * on it. Set uxMessagesWaiting before publishing the semaphore so
         * uxQueueMessagesSet does not open a second interrupt window. */
        _Static_assert(offsetof(OS_SEM, uxDummy4) == 56, "BR23 uxMessagesWaiting");
        if (xSemaphoreCreateCountingStatic(UINT8_MAX, 0, sem))
            sem->uxDummy4[0] = initial;
    }
    return OS_NO_ERR;
}

KERNEL_RAM(core) int os_sem_pend(OS_SEM *sem, int timeout)
{
    if (interrupt_active())
        return OS_ERR_PEND_ISR;
    TickType_t ticks = timeout ? (TickType_t)timeout : portMAX_DELAY;
    return xSemaphoreTake(sem, ticks) == pdPASS ? OS_NO_ERR : OS_TIMEOUT;
}

KERNEL_RAM(core) int os_sem_post(OS_SEM *sem)
{
    enum { SEMAPHORE_FULL = -14 };
    BaseType_t posted;
    if (interrupt_active()) {
        posted = xSemaphoreGiveFromISR(sem, NULL);
        /* SI also yields when the semaphore was already full. */
        vPortYield();
    } else {
        posted = xSemaphoreGive(sem);
    }
    return posted == pdPASS ? OS_NO_ERR : SEMAPHORE_FULL;
}
