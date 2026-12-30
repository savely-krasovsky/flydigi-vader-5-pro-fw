#include "kernel/kernel.h"
#include "kernel/context.h"
#include "kernel/mailbox.h"
#include "system/os/os_api.h"

KERNEL_RAM(core)
int os_task_create(TaskFunction_t task, void *p_arg, uint8_t prio, uint32_t stksize, int qsize,
                   const char *name)
{
    TaskHandle_t handle;
    int result = xTaskCreate(task, name, (uint16_t)stksize, p_arg, prio, &handle);
    if (result != pdPASS)
        return result;
    if (qsize)
        mailbox_attach(&handle, qsize);
    return 0;
}

KERNEL_RAM(core) const char *os_current_task_rom(void)
{
    return pcTaskGetName(xTaskGetCurrentTaskHandle());
}

KERNEL_RAM(core) void os_time_dly(int time_tick)
{
    vTaskDelay((TickType_t)time_tick);
}

/* A task that has already exited is no error. */
KERNEL_RAM(core) int os_task_del(const char *name)
{
    TaskHandle_t task = xTaskGetHandle(name);
    if (!task)
        return 0;
    OS_QUEUE *queue = mailbox_find(task);
    /* The address is only a key from here on, the task may be gone. The idle
     * task frees the stack of a task that deletes itself. */
    uintptr_t owner = (uintptr_t)task;
    vTaskDelete(task);
    if (queue)
        mailbox_detach(owner, queue);
    return 0;
}
