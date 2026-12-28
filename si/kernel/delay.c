#include "kernel/scheduler_port.h"

KERNEL_RAM(core) Task *task_current(void)
{
    Task *task;
    READ_CURRENT(task);
    return task;
}

/* Delay and event lists preserve FIFO order for identical keys. */
KERNEL_RAM(core) void list_insert(TaskList *list, TaskNode *node)
{
    ListLink *previous;
    if (node->link.key == UINT32_MAX)
        previous = list->end.previous;
    else {
        previous = &list->end;
        while (previous->next->key <= node->link.key)
            previous = previous->next;
    }

    node->link.next = previous->next;
    node->link.next->previous = &node->link;
    node->link.previous = previous;
    previous->next = &node->link;
    node->list = list;
    list->count++;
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
