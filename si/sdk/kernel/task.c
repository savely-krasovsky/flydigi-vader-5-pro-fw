#include "kernel/task.h"
#include "kernel/heap.h"
#include "kernel/mailbox.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
#include "kernel/stack.h"
#include "system/os/os_api.h"

KERNEL_RAM(core)
int xTaskCreate(TaskEntry entry, const char *name, uint16_t words, void *arg, unsigned priority,
                Task **handle)
{
    uint32_t *stack = stack_allocate(words * sizeof *stack);
    if (!stack)
        return -1;
    Task *task = pvPortMalloc(sizeof *task);
    if (!task) {
        stack_release(stack);
        return -1;
    }
    task->stack = stack;
    task->allocation = TASK_DYNAMIC;
    task->stack_words = words;
    /* Exception return pops whole words from the PI32v2 stack. */
    uintptr_t top = (uintptr_t)(stack + words - 1);
    top &= ~(_Alignof(uint32_t) - 1u);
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
    task->notification = 0;
    task->delay_aborted = 0;
    task->stack_pointer = stack_prepare((uint32_t *)top, entry, arg);
    if (handle)
        *handle = task;
    scheduler_add(task);
    return 1;
}

KERNEL_RAM(core)
int os_task_create(TaskEntry entry, void *arg, uint8_t priority, uint32_t words, int queue_bytes,
                   const char *name)
{
    Task *task;
    int result = xTaskCreate(entry, name, (uint16_t)words, arg, priority, &task);
    if (result != 1)
        return result;
    if (queue_bytes)
        mailbox_attach(&task, queue_bytes);
    return 0;
}

KERNEL_RAM(core) void *xTaskGetCurrentTaskHandle(void)
{
    Task *task;
    READ_CURRENT(task);
    return task;
}

KERNEL_RAM(core) const char *os_current_task_rom(void)
{
    Task *task = xTaskGetCurrentTaskHandle();
    if (!task)
        READ_CURRENT(task);
    /* The empty slot before startup resolves to the string at RAM offset 8. */
    return (const char *)((uintptr_t)task + offsetof(Task, name));
}

KERNEL_RAM(core) void os_time_dly(int time_tick)
{
    if (time_tick) {
        vTaskSuspendAll();
        delay_current(time_tick, false);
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
            stack_release(task->stack);
            /* fall through */
        case TASK_STATIC_STACK:
            vPortFree(task);
            break;
    }
}

/* A task that has already exited is no error. */
KERNEL_RAM(core) int os_task_del(const char *name)
{
    Task *task = task_find(name);
    if (!task)
        return 0;
    Queue *queue = mailbox_find(task);
    /* The address is only a key from here on, the task may be gone. The idle
     * task frees the stack of a task that deletes itself. */
    uintptr_t owner = (uintptr_t)task;
    scheduler_remove(task);
    if (queue)
        mailbox_detach(owner, queue);
    return 0;
}
