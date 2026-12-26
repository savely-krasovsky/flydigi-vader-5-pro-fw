#include "system/scheduler.h"
#include "system/interrupt.h"
#include "driver/br23.h"

static Task *first(const TaskList *list)
{
    return ((TaskNode *)list->end.next)->task;
}

/* Move the round-robin cursor past the sentinel before reading an owner. */
#define NEXT_TASK(target, list)                                                                    \
    do {                                                                                           \
        TaskList *queue = (list);                                                                  \
        queue->cursor = queue->cursor->next;                                                       \
        if (queue->cursor == &queue->end)                                                          \
            queue->cursor = queue->cursor->next;                                                   \
        (target) = ((TaskNode *)queue->cursor)->task;                                              \
    } while (0)

static void make_ready(Task *task)
{
    ready_mask |= 1u << task->priority;
    list_append(&ready_lists[task->priority], &task->state);
}

static void update_deadline(void)
{
    next_deadline = delayed_tasks->count ? first(delayed_tasks)->state.link.key : UINT32_MAX;
}

Task *task_current(void)
{
    critical_enter();
    Task *task = running_tasks[0];
    interrupt_unlock();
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
    if (!--suspend_depth && task_count) {
        Task *task = NULL;
        while (pending_ready.count) {
            task = first(&pending_ready);
            list_remove(&task->event);
            list_remove(&task->state);
            make_ready(task);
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
            scheduler_yield();
            yielded = true;
        }
    }
    interrupt_unlock();
    return yielded;
}

bool scheduler_tick(void)
{
    bool reschedule = false;
    if (suspend_depth) {
        deferred_ticks++;
    } else {
        uint32_t now = ++scheduler_ticks;
        if (!now) {
            TaskList *expired = delayed_tasks;
            delayed_tasks = overflow_tasks;
            overflow_tasks = expired;
            tick_wraps++;
            update_deadline();
        }
        if (now >= next_deadline) {
            critical_enter();
            while (delayed_tasks->count) {
                Task *task = first(delayed_tasks);
                if (task->state.link.key > now)
                    break;
                list_remove(&task->state);
                if (task->event.list)
                    list_remove(&task->event);
                make_ready(task);
                if (task->priority >= running_tasks[0]->priority)
                    reschedule = true;
            }
            update_deadline();
            interrupt_unlock();
        }
        if (ready_lists[task_current()->priority].count > 1)
            reschedule = true;
    }
    return reschedule || yield_pending;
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

bool scheduler_wake(TaskList *events)
{
    critical_enter();
    Task *task = first(events);
    list_remove(&task->event);
    if (suspend_depth) {
        list_append(&pending_ready, &task->event);
    } else {
        list_remove(&task->state);
        make_ready(task);
    }
    interrupt_unlock();

    bool preempt = task->priority > task_current()->priority;
    if (preempt)
        yield_pending = 1;
    update_deadline();
    return preempt;
}

void timeout_start(Timeout *timer)
{
    timer->wraps = tick_wraps;
    timer->start = scheduler_ticks;
}

bool timeout_expired(Timeout *timer, uint32_t *remaining)
{
    critical_enter();
    uint32_t now = scheduler_ticks;
    bool expired = false;
    if (task_current()->delay_aborted) {
        task_current()->delay_aborted = 0;
        expired = true;
    } else if (*remaining != UINT32_MAX) {
        uint32_t elapsed = now - timer->start;
        if ((tick_wraps != timer->wraps && now >= timer->start) || elapsed >= *remaining) {
            expired = true;
        } else {
            *remaining -= elapsed;
            timeout_start(timer);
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
    Task *task = NULL;
    for (unsigned i = PRIORITIES; i && !task; i--)
        task = find_in_list(&ready_lists[i - 1], name);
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

static void remove_ready(Task *task)
{
    if (!list_remove(&task->state) && !ready_lists[task->priority].count)
        ready_mask &= ~(1u << task->priority);
}

void scheduler_inherit(Task *owner)
{
    critical_enter();
    if (owner && owner->priority < task_current()->priority) {
        unsigned priority = task_current()->priority;
        /* An event group may own the sort key while its high bit is set. */
        if (!(owner->event.link.key & (1u << 31)))
            owner->event.link.key = PRIORITIES - priority;
        if (owner->state.list == &ready_lists[owner->priority]) {
            remove_ready(owner);
            owner->priority = priority;
            make_ready(owner);
        } else {
            owner->priority = priority;
        }
    }
    interrupt_unlock();
}

bool scheduler_release(Task *owner)
{
    if (!owner || --owner->mutexes || owner->priority == owner->base_priority)
        return false;
    critical_enter();
    remove_ready(owner);
    owner->priority = owner->base_priority;
    owner->event.link.key = PRIORITIES - owner->priority;
    make_ready(owner);
    interrupt_unlock();
    return true;
}

static void init_lists(void)
{
    for (unsigned i = 0; i < PRIORITIES; i++)
        list_init(&ready_lists[i]);
    list_init(&delay_lists[0]);
    list_init(&delay_lists[1]);
    list_init(&pending_ready);
    list_init(&terminated_tasks);
    list_init(&suspended_tasks);
    delayed_tasks = &delay_lists[0];
    overflow_tasks = &delay_lists[1];
}

void scheduler_add(Task *task)
{
    critical_enter();
    task_count++;
    if (!task_current()) {
        running_tasks[0] = task;
        if (task_count == 1)
            init_lists();
    } else if (!scheduler_running && task_current()->priority <= task->priority) {
        running_tasks[0] = task;
    }
    task->sequence = ++task_sequence;
    make_ready(task);
    interrupt_unlock();

    if (scheduler_running && task_current()->priority < task->priority)
        scheduler_yield();
}

void scheduler_remove(Task *task)
{
    critical_enter();
    remove_ready(task);
    if (task->event.list)
        list_remove(&task->event);
    task_sequence++;
    if (task == running_tasks[0]) {
        list_append(&terminated_tasks, &task->state);
        deleted_count++;
        if (scheduler_running)
            scheduler_yield();
    } else {
        task_count--;
        task_release(task);
        update_deadline();
    }
    interrupt_unlock();
}
