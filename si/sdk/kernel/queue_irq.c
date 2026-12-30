#include "kernel/queue_irq.h"
#include "kernel/queue.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
#include <string.h>

/* Called with interrupts masked. For a mutex, releasing the last lock
 * can lower the priority of its holder even if no task was waiting. */
KERNEL_RAM(core) bool enqueue(Queue *queue, const void *item)
{
    unsigned count = queue->count;
    bool reschedule = false;
    if (queue->item_size) {
        memcpy(queue->write, item, queue->item_size);
        queue->write += queue->item_size;
        if (queue->write >= queue->end)
            queue->write = queue->head;
    } else if (!queue->head) {
        reschedule = scheduler_release(queue->holder);
        queue->holder = NULL;
    }
    queue->count = count + 1;
    return reschedule;
}

KERNEL_RAM(core) bool scheduler_wake(TaskList *events)
{
    critical_enter();
    Task *task = FIRST_TASK(events);
    uxListRemove(&task->event);
    if (suspend_depth) {
        vListInsertEnd(&pending_ready, &task->event);
    } else {
        uxListRemove(&task->state);
        MAKE_READY(task);
    }
    interrupt_unlock();

    unsigned priority = task->priority;
    Task *current;
    READ_CURRENT(current);
    bool preempt = false;
    if (priority > current->priority) {
        preempt = true;
        yield_pending = 1;
    }
    update_deadline();
    return preempt;
}

KERNEL_RAM(core) void queue_send_irq(Queue *queue, const void *item, unsigned *preempt)
{
    critical_enter();
    if (queue->count < queue->capacity) {
        int8_t lock = queue->write_lock;
        enqueue(queue, item);
        if (lock != QUEUE_UNLOCKED)
            queue->write_lock = (int8_t)(lock + 1);
        else if (queue->receivers.count && scheduler_wake(&queue->receivers) && preempt)
            *preempt = 1;
    }
    interrupt_unlock();
}
