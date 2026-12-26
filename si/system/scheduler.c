#include "system/scheduler_port.h"
#include "driver/br23.h"

#define FIRST_TASK(list) (((TaskNode *)(list)->end.next)->task)

/* Move the round-robin cursor past the sentinel before reading an owner. */
#define NEXT_TASK(target, list)                                                                    \
    do {                                                                                           \
        TaskList *queue = (list);                                                                  \
        queue->cursor = queue->cursor->next;                                                       \
        if (queue->cursor == &queue->end)                                                          \
            queue->cursor = queue->cursor->next;                                                   \
        (target) = ((TaskNode *)queue->cursor)->task;                                              \
    } while (0)

#define MAKE_READY(task)                                                                           \
    do {                                                                                           \
        Task *const queued = (task);                                                               \
        ready_mask |= 1u << queued->priority;                                                      \
        list_append(&ready_lists[queued->priority], &queued->state);                               \
    } while (0)

static KERNEL_RAM(tick) void update_deadline(void)
{
    next_deadline = delayed_tasks->count ? FIRST_TASK(delayed_tasks)->state.link.key : UINT32_MAX;
}

Task *task_current(void)
{
    Task *task;
    READ_CURRENT(task);
    return task;
}

bool scheduler_select(void)
{
    if (suspend_depth) {
        yield_pending = 1;
        return false;
    }
    yield_pending = 0;
    critical_enter();
    /* The idle task keeps the ready mask nonzero. */
    unsigned priority = 31u - __builtin_clz(ready_mask);
    NEXT_TASK(selected_tasks[0], &ready_lists[priority]);
    interrupt_unlock();
    return true;
}

/* Publish the incoming task before acknowledging the software IRQ. */
void scheduler_switched(void)
{
    running_tasks[0] = selected_tasks[0];
    SWI_CLEAR = 1;
}

void scheduler_suspend(void)
{
    /* The corresponding resume releases this nested interrupt mask. */
    critical_enter();
    suspend_depth++;
}

bool scheduler_resume(void)
{
    bool yielded = false;
    kernel_assert(suspend_depth != 0);
    suspend_depth--;
    if (!suspend_depth && task_count) {
        Task *task = NULL;
        while (pending_ready.count) {
            task = FIRST_TASK(&pending_ready);
            list_remove(&task->event);
            list_remove(&task->state);
            MAKE_READY(task);
            if (task->priority >= running_tasks[0]->priority)
                yield_pending = 1;
        }
        if (task)
            update_deadline();

        unsigned elapsed = deferred_ticks;
        if (elapsed) {
            do {
                if (scheduler_tick())
                    yield_pending = 1;
            } while (--elapsed);
            deferred_ticks = 0;
        }
        if (yield_pending) {
            PORT_YIELD();
            yielded = true;
        }
    }
    interrupt_unlock();
    return yielded;
}

KERNEL_RAM(tick) unsigned scheduler_tick(void)
{
    unsigned reschedule = 0;
    if (suspend_depth) {
        deferred_ticks++;
    } else {
        uint32_t now = ++scheduler_ticks;
        if (!now) {
            kernel_assert(delayed_tasks->count == 0);
            TaskList *expired = delayed_tasks;
            delayed_tasks = overflow_tasks;
            overflow_tasks = expired;
            tick_wraps++;
            update_deadline();
        }
        if (now >= next_deadline) {
            critical_enter();
            for (;;) {
                if (!delayed_tasks->count) {
                    next_deadline = UINT32_MAX;
                    break;
                }
                Task *task = FIRST_TASK(delayed_tasks);
                uint32_t deadline = task->state.link.key;
                if (now < deadline) {
                    next_deadline = deadline;
                    break;
                }
                list_remove(&task->state);
                if (task->event.list)
                    list_remove(&task->event);
                MAKE_READY(task);
                if (task->priority >= running_tasks[0]->priority)
                    reschedule = 1;
            }
            interrupt_unlock();
        }
        Task *current;
        READ_CURRENT(current);
        if (ready_lists[current->priority].count > 1)
            reschedule = 1;
    }
    if (yield_pending)
        reschedule = 1;
    return reschedule;
}

static void delay_current(uint32_t duration, bool allow_forever)
{
    uint32_t now = scheduler_ticks;
    task_current()->delay_aborted = 0;
    critical_enter();
    if (!list_remove(&task_current()->state))
        ready_mask &= ~(1u << task_current()->priority);
    interrupt_unlock();

    if (allow_forever && duration == UINT32_MAX) {
        list_append(&suspended_tasks, &task_current()->state);
        return;
    }
    uint32_t deadline = now + duration;
    task_current()->state.link.key = deadline;
    if (deadline < now) {
        list_insert(overflow_tasks, &task_current()->state);
    } else {
        list_insert(delayed_tasks, &task_current()->state);
        if (deadline < next_deadline)
            next_deadline = deadline;
    }
}

void task_delay(unsigned duration)
{
    if (duration) {
        scheduler_suspend();
        delay_current(duration, false);
        if (scheduler_resume())
            return;
    }
    scheduler_yield();
}

void scheduler_wait(TaskList *events, uint32_t duration)
{
    list_insert(events, &task_current()->event);
    delay_current(duration, true);
}

KERNEL_RAM(queue_irq) bool scheduler_wake(TaskList *events)
{
    critical_enter();
    Task *task = FIRST_TASK(events);
    list_remove(&task->event);
    if (suspend_depth) {
        list_append(&pending_ready, &task->event);
    } else {
        list_remove(&task->state);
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

KERNEL_RAM(timeout) void timeout_start(Timeout *timer)
{
    STAMP_TIMEOUT(timer);
}

KERNEL_RAM(timeout) bool timeout_expired(Timeout *timer, uint32_t *remaining)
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

/* A search walks the round-robin cursor, including one wrap past the
 * first task. This also changes the next selection at that priority. */
static Task *find_in_list(TaskList *list, const char *name)
{
    if (!list->count)
        return NULL;
    Task *start;
    NEXT_TASK(start, list);
    Task *task;
    do {
        NEXT_TASK(task, list);
        for (unsigned i = 0; i < TASK_NAME_SIZE; i++) {
            if (task->name[i] != name[i])
                break;
            if (!task->name[i])
                return task;
        }
    } while (task != start);
    return NULL;
}

Task *task_find(const char *name)
{
    scheduler_suspend();
    Task *task;
    unsigned i = PRIORITIES;
    do {
        task = find_in_list(&ready_lists[--i], name);
        if (task)
            break;
    } while (i);
    if (!task)
        task = find_in_list(delayed_tasks, name);
    if (!task)
        task = find_in_list(overflow_tasks, name);
    if (!task)
        task = find_in_list(&suspended_tasks, name);
    if (!task)
        task = find_in_list(&terminated_tasks, name);
    scheduler_resume();
    return task;
}

#define REMOVE_READY(task)                                                                         \
    do {                                                                                           \
        Task *const queued = (task);                                                               \
        if (!list_remove(&queued->state) && !ready_lists[queued->priority].count)                  \
            ready_mask &= ~(1u << queued->priority);                                               \
    } while (0)

KERNEL_RAM(queue_receive) void scheduler_inherit(Task *owner)
{
    critical_enter();
    if (owner) {
        unsigned priority = owner->priority;
        Task *current;
        READ_CURRENT(current);
        if (priority < current->priority) {
            /* An event group may own the sort key while its high bit is set. */
            if (!(owner->event.link.key & (1u << 31))) {
                READ_CURRENT(current);
                owner->event.link.key = PRIORITIES - current->priority;
            }
            if (owner->state.list == &ready_lists[owner->priority]) {
                REMOVE_READY(owner);
                READ_CURRENT(current);
                owner->priority = current->priority;
                MAKE_READY(owner);
            } else {
                READ_CURRENT(current);
                owner->priority = current->priority;
            }
        }
    }
    interrupt_unlock();
}

bool scheduler_release(Task *owner)
{
    if (!owner)
        return false;
    Task *current;
    READ_CURRENT(current);
    kernel_assert(owner == current);
    kernel_assert(owner->mutexes);
    if (--owner->mutexes || owner->priority == owner->base_priority)
        return false;
    critical_enter();
    REMOVE_READY(owner);
    owner->priority = owner->base_priority;
    owner->event.link.key = PRIORITIES - owner->priority;
    MAKE_READY(owner);
    interrupt_unlock();
    return true;
}

static KERNEL_RAM(task_init) void init_lists(void)
{
    for (unsigned i = 0; i < PRIORITIES; i++)
        list_init(&ready_lists[i]);
    list_init(&delay_bank_a);
    list_init(&delay_bank_b);
    list_init(&pending_ready);
    list_init(&terminated_tasks);
    list_init(&suspended_tasks);
    delayed_tasks = &delay_bank_a;
    overflow_tasks = &delay_bank_b;
}

KERNEL_RAM(task_init) void scheduler_add(Task *task)
{
    critical_enter();
    task_count++;
    Task *current;
    READ_CURRENT(current);
    if (!current) {
        running_tasks[0] = task;
        if (task_count == 1)
            init_lists();
    } else if (!scheduler_running) {
        READ_CURRENT(current);
        if (current->priority <= task->priority)
            running_tasks[0] = task;
    }
    task->sequence = ++task_sequence;
    MAKE_READY(task);
    interrupt_unlock();

    if (scheduler_running) {
        READ_CURRENT(current);
        if (current->priority < task->priority)
            PORT_YIELD();
    }
}

KERNEL_RAM(task_delete) void scheduler_remove(Task *task)
{
    critical_enter();
    if (!task)
        READ_CURRENT(task);
    uintptr_t identity = (uintptr_t)task;
    REMOVE_READY(task);
    if (task->event.list)
        list_remove(&task->event);
    task_sequence++;
    if (identity == (uintptr_t)running_tasks[0]) {
        list_append(&terminated_tasks, &task->state);
        deleted_count++;
    } else {
        task_count--;
        task_release(task);
        update_deadline();
    }
    if (scheduler_running && identity == (uintptr_t)running_tasks[0]) {
        kernel_assert(!suspend_depth);
        PORT_YIELD();
    }
    interrupt_unlock();
}
