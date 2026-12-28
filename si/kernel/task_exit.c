#include "kernel/task.h"
#include "kernel/heap.h"
#include "kernel/mailbox.h"
#include "kernel/scheduler_port.h"
#include "kernel/stack.h"

KERNEL_RAM(core) void queue_destroy(Queue *queue)
{
    queue->type = QUEUE_DATA;
    if (!queue->is_static)
        heap_release(queue);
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
