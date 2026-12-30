#include "kernel/queue.h"
#include "kernel/heap.h"
#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/queue_irq.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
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

KERNEL_RAM(core) bool queue_empty(const Queue *queue)
{
    critical_enter();
    bool empty = !queue->count;
    local_irq_enable();
    return empty;
}

/* While the scheduler is suspended, an interrupt can still transfer data. The
 * lock bytes count the tasks to wake when the lists may change again. */
static KERNEL_RAM(core) void queue_lock(Queue *queue)
{
    critical_enter();
    if (queue->read_lock == QUEUE_UNLOCKED)
        queue->read_lock = 0;
    if (queue->write_lock == QUEUE_UNLOCKED)
        queue->write_lock = 0;
    local_irq_enable();
}

static KERNEL_RAM(core) void wake_waiters(TaskList *waiters, volatile int8_t *lock)
{
    critical_enter();
    for (int8_t pending = *lock; pending > 0 && waiters->count; pending--) {
        if (scheduler_wake(waiters))
            yield_pending = 1;
    }
    *lock = QUEUE_UNLOCKED;
    local_irq_enable();
}

KERNEL_RAM(core) void queue_unlock(Queue *queue)
{
    wake_waiters(&queue->receivers, &queue->write_lock);
    wake_waiters(&queue->senders, &queue->read_lock);
}

/* A sender never waits for room. Returns false if the queue is full. */
KERNEL_RAM(core) bool queue_send(Queue *queue, const void *item)
{
    critical_enter();
    bool room = queue->count < queue->capacity;
    if (room) {
        bool reschedule = enqueue(queue, item);
        if (queue->receivers.count)
            reschedule = scheduler_wake(&queue->receivers);
        if (reschedule)
            PORT_YIELD();
    }
    local_irq_enable();
    return room;
}

/* The caller holds the interrupt lock and has seen count items. */
static KERNEL_RAM(core) void take_item(Queue *queue, void *item, unsigned count, bool peek)
{
    uint8_t *position = queue->last_read;
    dequeue(queue, item);
    TaskList *waiters = &queue->senders;
    if (peek) {
        queue->last_read = position;
        waiters = &queue->receivers;
    } else {
        queue->count = count - 1;
        if (!queue->head) {
            /* The item of a mutex is its ownership. */
            Task *owner;
            READ_CURRENT(owner);
            if (owner) {
                READ_CURRENT(owner);
                owner->mutexes++;
            }
            READ_CURRENT(owner);
            queue->holder = owner;
        }
    }
    if (waiters->count && scheduler_wake(waiters))
        PORT_YIELD();
}

/* Returns false if the time is over and the queue is still empty. */
static KERNEL_RAM(core) bool wait_for_item(Queue *queue, Timeout *timer, uint32_t *ticks)
{
    scheduler_suspend();
    queue_lock(queue);
    if (timeout_expired(timer, ticks)) {
        queue_unlock(queue);
        scheduler_resume();
        return !queue_empty(queue);
    }
    if (!queue_empty(queue)) {
        queue_unlock(queue);
        scheduler_resume();
        return true;
    }
    if (!queue->head)
        scheduler_inherit(queue->holder);
    scheduler_wait(&queue->receivers, *ticks);
    queue_unlock(queue);
    if (!scheduler_resume())
        PORT_YIELD();
    return true;
}

KERNEL_RAM(core) int queue_receive(Queue *queue, void *item, uint32_t ticks, bool peek)
{
    Timeout timer;
    bool timing = false;
    for (;;) {
        critical_enter();
        unsigned count = queue->count;
        if (count) {
            take_item(queue, item, count, peek);
            local_irq_enable();
            return QUEUE_RECEIVED;
        }
        if (!ticks) {
            local_irq_enable();
            return 0;
        }
        if (!timing) {
            STAMP_TIMEOUT(&timer);
            timing = true;
        }
        local_irq_enable();
        if (!wait_for_item(queue, &timer, &ticks))
            return 0;
    }
}

KERNEL_RAM(core) unsigned queue_count(const Queue *queue)
{
    critical_enter();
    unsigned count = queue->count;
    local_irq_enable();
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
        queue->read_lock = (int8_t)(lock + 1);
    }
}

KERNEL_RAM(core)
Queue *queue_init(unsigned capacity, unsigned item_size, uint8_t *storage, Queue *queue,
                  QueueType type)
{
    queue->is_static = 1;
    /* A semaphore has no storage. A null head would make it a mutex, which has
     * a holder in place of the end pointer. */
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
    vListInitialise(&queue->senders);
    vListInitialise(&queue->receivers);
    local_irq_enable();

    queue->type = type;
    return queue;
}

KERNEL_RAM(core) void queue_destroy(Queue *queue)
{
    queue->type = QUEUE_DATA;
    if (!queue->is_static)
        heap_release(queue);
}
