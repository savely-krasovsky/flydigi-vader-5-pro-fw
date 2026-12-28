#include "kernel/task.h"
#include "kernel/heap.h"
#include "kernel/mailbox.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
#include "kernel/stack.h"

KERNEL_RAM(core)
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

KERNEL_RAM(core)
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

KERNEL_RAM(core) Task *task_current(void)
{
    Task *task;
    READ_CURRENT(task);
    return task;
}

/* The scheduler is suspended, but an interrupt can still run between
 * list updates. Each access to the current task takes its own mask. */
KERNEL_RAM(core) void delay_current(uint32_t duration, bool allow_forever)
{
    uint32_t now = scheduler_ticks;
    Task *task;
    READ_CURRENT(task);
    task->delay_aborted = 0;
    critical_enter();
    READ_CURRENT(task);
    if (!list_remove(&task->state)) {
        READ_CURRENT(task);
        ready_mask &= ~(1u << task->priority);
    }
    interrupt_unlock();

    if (allow_forever && duration == UINT32_MAX) {
        READ_CURRENT(task);
        list_append(&suspended_tasks, &task->state);
        return;
    }
    uint32_t deadline = now + duration;
    READ_CURRENT(task);
    task->state.link.key = deadline;
    if (deadline < now) {
        TaskList *list = overflow_tasks;
        READ_CURRENT(task);
        list_insert(list, &task->state);
    } else {
        TaskList *list = delayed_tasks;
        READ_CURRENT(task);
        list_insert(list, &task->state);
        if (deadline < next_deadline)
            next_deadline = deadline;
    }
}

KERNEL_RAM(core) void task_delay(unsigned duration)
{
    if (duration) {
        scheduler_suspend();
        delay_current(duration, false);
        if (scheduler_resume())
            return;
    }
    PORT_YIELD();
}

KERNEL_RAM(core) void task_release(Task *task)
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

/* The RTOS reports success even when the task has already exited. */
KERNEL_RAM(core) int task_delete(const char *name)
{
    Task *task = task_find(name);
    if (!task)
        return 0;
    Queue *queue = mailbox_find(task);
    /* The registry stores the task address as its key. A task deleting
     * itself leaves its live stack for the idle task to reclaim. */
    uintptr_t owner = (uintptr_t)task;
    scheduler_remove(task);
    if (queue)
        mailbox_detach(owner, queue);
    return 0;
}
