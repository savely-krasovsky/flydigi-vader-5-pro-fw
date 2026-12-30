#include "kernel/task.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
#include "kernel/stack.h"

KERNEL_RAM(core)
BaseType_t xTaskCreate(TaskFunction_t entry, const char *name, uint16_t words, void *arg,
                       UBaseType_t priority, TaskHandle_t *handle)
{
    StackType_t *stack = pvPortVMallocStack(words * sizeof *stack);
    if (!stack)
        return errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY;
    Task *task = pvPortMalloc(sizeof *task);
    if (!task) {
        vPortVFreeStack(stack);
        return errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY;
    }
    task->stack = stack;
    task->allocation = TASK_DYNAMIC;
    task->stack_words = words;
    /* Exception return pops whole words from the PI32v2 stack. */
    uintptr_t top = (uintptr_t)(stack + words - 1);
    top &= ~(_Alignof(StackType_t) - 1u);
    for (unsigned i = 0; i < sizeof task->name; i++) {
        task->name[i] = name[i];
        if (!name[i])
            break;
    }
    task->name[sizeof task->name - 1] = 0;
    if (priority >= PRIORITIES)
        priority = PRIORITIES - 1;
    task->priority = priority;
    task->base_priority = priority;
    task->mutexes = 0;
    task->state.list = NULL;
    task->event.list = NULL;
    task->state.task = task;
    task->event.link.key = PRIORITIES - priority;
    task->event.task = task;
    task->tag = NULL;
    task->delay_aborted = 0;
    task->stack_pointer = pxPortInitialiseStack((StackType_t *)top, entry, arg);
    if (handle)
        *handle = task;
    scheduler_add(task);
    return pdPASS;
}

KERNEL_RAM(core) TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    Task *task;
    READ_CURRENT(task);
    return task;
}

KERNEL_RAM(core) void *uxTaskStack(TaskHandle_t handle)
{
    Task *task = handle;
    return task->stack;
}

KERNEL_RAM(core) char *pcTaskGetName(TaskHandle_t handle)
{
    Task *task = handle;
    if (!task)
        READ_CURRENT(task);
    /* The empty slot before startup resolves to the string at RAM offset 8. */
    return (char *)((uintptr_t)task + offsetof(Task, name));
}

KERNEL_RAM(core) void vTaskDelay(TickType_t ticks)
{
    if (ticks) {
        vTaskSuspendAll();
        delay_current(ticks, false);
        if (xTaskResumeAll())
            return;
    }
    vPortYield();
}

KERNEL_RAM(core) void task_release(Task *task)
{
    switch (task->allocation) {
        case TASK_STATIC:
            break;
        case TASK_DYNAMIC:
        default:
            vPortVFreeStack(task->stack);
            /* fall through */
        case TASK_STATIC_STACK:
            vPortFree(task);
            break;
    }
}
