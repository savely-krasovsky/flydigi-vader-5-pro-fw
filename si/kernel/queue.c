#include "kernel/queue.h"
#include "kernel/heap.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/queue_irq.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
#include "kernel/semaphore.h"
#include <string.h>

static KERNEL_RAM(core) void dequeue(Queue *queue, void *item)
{
    if (!queue->item_size)
        return;
    queue->last_read += queue->item_size;
    if (queue->last_read >= queue->end)
        queue->last_read = queue->head;
    memcpy(item, queue->last_read, queue->item_size);
}

KERNEL_RAM(core) void timeout_start(Timeout *timer)
{
    STAMP_TIMEOUT(timer);
}

KERNEL_RAM(core) bool timeout_expired(Timeout *timer, uint32_t *remaining)
{
    critical_enter();
    uint32_t now = scheduler_ticks;
    bool expired = false;
    Task *current;
    READ_CURRENT(current);
    if (current->delay_aborted) {
        READ_CURRENT(current);
        current->delay_aborted = 0;
        expired = true;
    } else if (*remaining != UINT32_MAX) {
        if (tick_wraps != timer->wraps && now >= timer->start) {
            expired = true;
        } else if (now - timer->start < *remaining) {
            *remaining -= now - timer->start;
            timeout_start(timer);
        } else {
            expired = true;
        }
    }
    interrupt_unlock();
    return expired;
}

KERNEL_RAM(core) bool queue_empty(const Queue *queue)
{
    critical_enter();
    bool empty = !queue->count;
    interrupt_unlock();
    return empty;
}

KERNEL_RAM(core) void scheduler_wait(TaskList *events, uint32_t duration)
{
    Task *task;
    READ_CURRENT(task);
    list_insert(events, &task->event);
    delay_current(duration, true);
}

/* While the scheduler is suspended, interrupts may still transfer data.
 * The lock bytes count wakeups to process when the lists are safe again. */
#define QUEUE_LOCK(target)                                                                         \
    do {                                                                                           \
        Queue *const locked = (target);                                                            \
        critical_enter();                                                                          \
        if (locked->read_lock == QUEUE_UNLOCKED)                                                   \
            locked->read_lock = 0;                                                                 \
        if (locked->write_lock == QUEUE_UNLOCKED)                                                  \
            locked->write_lock = 0;                                                                \
        interrupt_unlock();                                                                        \
    } while (0)

#define WAKE_WAITERS(queue, waiters, lock)                                                         \
    do {                                                                                           \
        Queue *const target = (queue);                                                             \
        critical_enter();                                                                          \
        for (int8_t pending = target->lock; pending > 0 && target->waiters.count; pending--) {     \
            if (scheduler_wake(&target->waiters))                                                  \
                yield_pending = 1;                                                                 \
        }                                                                                          \
        target->lock = QUEUE_UNLOCKED;                                                             \
        interrupt_unlock();                                                                        \
    } while (0)

KERNEL_RAM(core) void queue_unlock(Queue *queue)
{
    WAKE_WAITERS(queue, receivers, write_lock);
    WAKE_WAITERS(queue, senders, read_lock);
}

static bool queue_full(const Queue *queue)
{
    critical_enter();
    bool full = queue->count == queue->capacity;
    interrupt_unlock();
    return full;
}

static KERNEL_RAM(core) bool queue_send_wait(Queue *queue, const void *item, uint32_t ticks)
{
    Timeout timer;
    unsigned timing = 0;

    kernel_assert(!(scheduler_running && suspend_depth && ticks));

    TaskList *senders = &queue->senders;
    for (;;) {
        critical_enter();
        if (queue->count < queue->capacity) {
            bool reschedule = enqueue(queue, item);
            if (queue->receivers.count) {
                if (scheduler_wake(&queue->receivers))
                    PORT_YIELD();
            } else if (reschedule) {
                PORT_YIELD();
            }
            interrupt_unlock();
            return true;
        }
        if (!ticks) {
            interrupt_unlock();
            return false;
        }
        if (!timing) {
            STAMP_TIMEOUT(&timer);
            timing = 1;
        }
        interrupt_unlock();

        scheduler_suspend();
        QUEUE_LOCK(queue);
        if (timeout_expired(&timer, &ticks)) {
            queue_unlock(queue);
            scheduler_resume();
            return false;
        }
        if (queue_full(queue)) {
            scheduler_wait(senders, ticks);
            queue_unlock(queue);
            if (!scheduler_resume())
                PORT_YIELD();
        } else {
            queue_unlock(queue);
            scheduler_resume();
        }
    }
}

/* Every sender on this board requests a nonblocking append. */
KERNEL_RAM(core) bool queue_send(Queue *queue, const void *item)
{
    return queue_send_wait(queue, item, 0);
}

/* The task path appends an empty item. The interrupt path can update
 * the count directly because a semaphore has no storage or mutex owner. */
KERNEL_RAM(core) void semaphore_post(Semaphore *sem)
{
    if (!interrupt_active()) {
        queue_send(sem, NULL);
        return;
    }

    critical_enter();
    unsigned count = sem->count;
    if (count < sem->capacity) {
        int lock = sem->write_lock;
        sem->count = count + 1;
        if (lock != QUEUE_UNLOCKED)
            sem->write_lock = lock + 1;
        else if (sem->receivers.count)
            scheduler_wake(&sem->receivers);
    }
    interrupt_unlock();
    PORT_YIELD();
}

KERNEL_RAM(core) int queue_receive(Queue *queue, void *item, uint32_t ticks, bool peek)
{
    TaskList *receivers = &queue->receivers;
    Timeout timer;
    unsigned timing = 0;
    for (;;) {
        critical_enter();
        unsigned count = queue->count;
        if (count) {
            uint8_t *position = queue->last_read;
            dequeue(queue, item);
            if (!peek) {
                queue->count = count - 1;
                if (!queue->head) {
                    Task *owner;
                    READ_CURRENT(owner);
                    if (owner) {
                        READ_CURRENT(owner);
                        owner->mutexes++;
                    }
                    READ_CURRENT(owner);
                    queue->holder = owner;
                }
                if (queue->senders.count && scheduler_wake(&queue->senders))
                    PORT_YIELD();
            } else {
                queue->last_read = position;
                if (receivers->count && scheduler_wake(receivers))
                    PORT_YIELD();
            }
            interrupt_unlock();
            return QUEUE_RECEIVED;
        }
        if (!ticks) {
            interrupt_unlock();
            return 0;
        }
        if (!timing) {
            STAMP_TIMEOUT(&timer);
            timing = 1;
        }
        interrupt_unlock();

        scheduler_suspend();
        QUEUE_LOCK(queue);
        if (!timeout_expired(&timer, &ticks)) {
            if (queue_empty(queue)) {
                if (!queue->head)
                    scheduler_inherit(queue->holder);
                scheduler_wait(receivers, ticks);
                queue_unlock(queue);
                if (!scheduler_resume())
                    PORT_YIELD();
            } else {
                queue_unlock(queue);
                scheduler_resume();
            }
        } else {
            queue_unlock(queue);
            scheduler_resume();
            if (queue_empty(queue))
                return 0;
        }
    }
}

KERNEL_RAM(core) unsigned queue_count(const Queue *queue)
{
    critical_enter();
    unsigned count = queue->count;
    interrupt_unlock();
    return count;
}

/* The interrupt-side caller already holds the mask. */
KERNEL_RAM(core) void queue_receive_irq(Queue *queue, void *item)
{
    unsigned count = queue->count;
    if (!count)
        return;
    int8_t lock = queue->read_lock;
    dequeue(queue, item);
    queue->count = count - 1;
    if (lock == QUEUE_UNLOCKED) {
        if (queue->senders.count)
            scheduler_wake(&queue->senders);
    } else {
        queue->read_lock = lock + 1;
    }
}

KERNEL_RAM(core)
Queue *queue_init(unsigned capacity, unsigned item_size, uint8_t *storage, Queue *queue,
                  QueueType type)
{
    /* The static queue API checks its reserved storage against the internal
     * queue type even with assertion reporting disabled. */
    volatile size_t allocated = QUEUE_CONTROL_BYTES;
    kernel_assert(allocated == sizeof *queue);
    queue->is_static = 1;
    /* A counting semaphore stores no payload. Reserve a null head for
     * mutexes, which track ownership in place of the end pointer. */
    if (item_size == 0)
        queue->head = (uint8_t *)queue;
    else
        queue->head = storage;
    queue->capacity = capacity;
    queue->item_size = item_size;

    critical_enter();
    queue->end = queue->head + queue->capacity * queue->item_size;
    queue->count = 0;
    queue->write = queue->head;
    queue->last_read = queue->head + (queue->capacity - 1) * queue->item_size;
    queue->read_lock = QUEUE_UNLOCKED;
    queue->write_lock = QUEUE_UNLOCKED;
    list_init(&queue->senders);
    list_init(&queue->receivers);
    interrupt_unlock();

    queue->type = type;
    return queue;
}

KERNEL_RAM(core) void queue_destroy(Queue *queue)
{
    queue->type = QUEUE_DATA;
    if (!queue->is_static)
        heap_release(queue);
}
