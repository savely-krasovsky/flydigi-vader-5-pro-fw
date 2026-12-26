#include "system/queue.h"
#include "system/heap.h"
#include "system/context.h"
#include "system/interrupt.h"
#include "system/scheduler.h"
#include <string.h>

Queue *queue_init(unsigned capacity, unsigned item_size, uint8_t *storage, Queue *queue,
                  QueueType type)
{
    queue->is_static = 1;
    /* A counting semaphore stores no payload. Reserve a null head for
     * mutexes, which track ownership in place of the end pointer. */
    queue->head = item_size ? storage : (uint8_t *)queue;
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

unsigned queue_count(const Queue *queue)
{
    critical_enter();
    unsigned count = queue->count;
    interrupt_unlock();
    return count;
}

bool queue_empty(const Queue *queue)
{
    critical_enter();
    bool empty = !queue->count;
    interrupt_unlock();
    return empty;
}

/* Called with interrupts masked. For a mutex, releasing the last lock
 * can lower the priority of its holder even if no task was waiting. */
static bool enqueue(Queue *queue, const void *item)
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

static void dequeue(Queue *queue, void *item)
{
    if (!queue->item_size)
        return;
    queue->last_read += queue->item_size;
    if (queue->last_read >= queue->end)
        queue->last_read = queue->head;
    memcpy(item, queue->last_read, queue->item_size);
}

KERNEL_RAM(queue_irq) void queue_send_irq(Queue *queue, const void *item, unsigned *preempt)
{
    critical_enter();
    if (queue->count < queue->capacity) {
        int lock = queue->write_lock;
        enqueue(queue, item);
        if (lock != QUEUE_UNLOCKED)
            queue->write_lock = lock + 1;
        else if (queue->receivers.count && scheduler_wake(&queue->receivers) && preempt)
            *preempt = 1;
    }
    interrupt_unlock();
}

/* The interrupt-side caller already holds the mask. */
void queue_receive_irq(Queue *queue, void *item)
{
    unsigned count = queue->count;
    if (!count)
        return;
    int lock = queue->read_lock;
    dequeue(queue, item);
    queue->count = count - 1;
    if (lock != QUEUE_UNLOCKED)
        queue->read_lock = lock + 1;
    else if (queue->senders.count)
        scheduler_wake(&queue->senders);
}

/* While the scheduler is suspended, interrupts may still transfer data.
 * The lock bytes count wakeups to process when the lists are safe again. */
static void queue_lock(Queue *queue)
{
    critical_enter();
    if (queue->read_lock == QUEUE_UNLOCKED)
        queue->read_lock = 0;
    if (queue->write_lock == QUEUE_UNLOCKED)
        queue->write_lock = 0;
    interrupt_unlock();
}

static void wake_waiters(TaskList *waiters, volatile int8_t *lock)
{
    critical_enter();
    for (int pending = *lock; pending > 0 && waiters->count; pending--)
        if (scheduler_wake(waiters))
            yield_pending = 1;
    *lock = QUEUE_UNLOCKED;
    interrupt_unlock();
}

void queue_unlock(Queue *queue)
{
    wake_waiters(&queue->receivers, &queue->write_lock);
    wake_waiters(&queue->senders, &queue->read_lock);
}

static bool queue_full(const Queue *queue)
{
    critical_enter();
    bool full = queue->count == queue->capacity;
    interrupt_unlock();
    return full;
}

static bool queue_send_wait(Queue *queue, const void *item, uint32_t ticks)
{
    Timeout timer;
    bool timing = false;

    kernel_assert(!(scheduler_running && suspend_depth && ticks));

    for (;;) {
        critical_enter();
        if (queue->count < queue->capacity) {
            bool reschedule = enqueue(queue, item);
            if (queue->receivers.count) {
                if (scheduler_wake(&queue->receivers))
                    scheduler_yield();
            } else if (reschedule) {
                scheduler_yield();
            }
            interrupt_unlock();
            return true;
        }
        if (!ticks) {
            interrupt_unlock();
            return false;
        }
        if (!timing) {
            timeout_start(&timer);
            timing = true;
        }
        interrupt_unlock();

        scheduler_suspend();
        queue_lock(queue);
        if (timeout_expired(&timer, &ticks)) {
            queue_unlock(queue);
            scheduler_resume();
            return false;
        }
        if (queue_full(queue)) {
            scheduler_wait(&queue->senders, ticks);
            queue_unlock(queue);
            if (!scheduler_resume())
                scheduler_yield();
        } else {
            queue_unlock(queue);
            scheduler_resume();
        }
    }
}

/* Every sender on this board requests a nonblocking append. */
bool queue_send(Queue *queue, const void *item)
{
    return queue_send_wait(queue, item, 0);
}

bool queue_receive(Queue *queue, void *item, uint32_t ticks, bool peek)
{
    Timeout timer;
    bool timing = false;
    for (;;) {
        critical_enter();
        unsigned count = queue->count;
        if (count) {
            uint8_t *position = queue->last_read;
            dequeue(queue, item);
            TaskList *waiters;
            if (peek) {
                queue->last_read = position;
                waiters = &queue->receivers;
            } else {
                queue->count = count - 1;
                if (!queue->head) {
                    Task *owner = task_current();
                    if (owner)
                        owner->mutexes++;
                    queue->holder = owner;
                }
                waiters = &queue->senders;
            }
            if (waiters->count && scheduler_wake(waiters))
                scheduler_yield();
            interrupt_unlock();
            return true;
        }
        if (!ticks) {
            interrupt_unlock();
            return false;
        }
        if (!timing) {
            timeout_start(&timer);
            timing = true;
        }
        interrupt_unlock();

        scheduler_suspend();
        queue_lock(queue);
        if (timeout_expired(&timer, &ticks)) {
            queue_unlock(queue);
            scheduler_resume();
            if (queue_empty(queue))
                return false;
        } else if (queue_empty(queue)) {
            if (!queue->head)
                scheduler_inherit(queue->holder);
            scheduler_wait(&queue->receivers, ticks);
            queue_unlock(queue);
            if (!scheduler_resume())
                scheduler_yield();
        } else {
            queue_unlock(queue);
            scheduler_resume();
        }
    }
}

void queue_destroy(Queue *queue)
{
    queue->type = QUEUE_DATA;
    if (!queue->is_static)
        heap_release(queue);
}
