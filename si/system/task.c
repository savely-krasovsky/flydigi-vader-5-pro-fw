#include "system/task.h"
#include "system/heap.h"
#include "system/mailbox.h"
#include "system/scheduler_port.h"
#include "system/stack.h"
#include "system/task_config.h"

KERNEL_RAM(task_init)
int task_create(TaskEntry entry, const char *name, uint16_t words, unsigned priority, Task **handle)
{
    uint32_t *stack = stack_allocate(words * sizeof *stack);
    if (!stack)
        return -1;
    Task *task = heap_allocate(sizeof *task);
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
    task->stack_pointer = stack_prepare((uint32_t *)top, entry);
    if (handle)
        *handle = task;
    scheduler_add(task);
    return 1;
}

KERNEL_RAM(task_init)
int task_spawn(TaskEntry entry, unsigned priority, unsigned words, int queue_bytes,
               const char *name)
{
    Task *task;
    int result = task_create(entry, name, words, priority, &task);
    if (result != 1)
        return result;
    if (queue_bytes)
        mailbox_attach(&task, queue_bytes);
    return 0;
}

KERNEL_RAM(task_delete) void task_release(Task *task)
{
    switch (task->allocation) {
        case TASK_STATIC:
            break;
        case TASK_DYNAMIC:
        default:
            stack_release(task->stack);
            /* Fall through to release the dynamically allocated control block. */
        case TASK_STATIC_STACK:
            heap_release(task);
            break;
    }
}

KERNEL_RAM(task_delete) void task_delete(const char *name)
{
    Task *task = task_find(name);
    if (!task)
        return;
    Queue *queue = mailbox_find(task);
    /* The registry stores the task address as its key. A task deleting
     * itself leaves its live stack for the idle task to reclaim. */
    uintptr_t owner = (uintptr_t)task;
    scheduler_remove(task);
    if (queue)
        mailbox_detach(owner, queue);
}

const char *task_current_name(void)
{
    critical_enter();
    Task *task = task_current();
    if (!task)
        READ_CURRENT(task);
    const char *name = task_name(task->name);
    interrupt_unlock();
    return name;
}
