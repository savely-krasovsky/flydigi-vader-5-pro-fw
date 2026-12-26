#include "system/scheduler.h"
#include "system/interrupt.h"
#include "driver/br23.h"

Scheduler scheduler;
TaskLists task_lists;

static Task *first(const TaskList *list)
{
    return ((TaskNode *)list->end.next)->task;
}

static Task *advance(TaskList *list)
{
    list->cursor = list->cursor->next;
    if (list->cursor == &list->end)
        list->cursor = list->cursor->next;
    return ((TaskNode *)list->cursor)->task;
}

static void make_ready(Task *task)
{
    scheduler.ready_mask |= 1u << task->priority;
    list_append(&task_lists.ready[task->priority], &task->state);
}

static void update_deadline(void)
{
    scheduler.next_deadline =
        task_lists.delayed->count ? first(task_lists.delayed)->state.link.key : UINT32_MAX;
}

Task *task_current(void)
{
    critical_enter();
    Task *task = scheduler.running;
    interrupt_unlock();
    return task;
}

bool scheduler_select(void)
{
    if (scheduler.suspend_depth) {
        scheduler.yield_pending = 1;
        return false;
    }
    scheduler.yield_pending = 0;
    critical_enter();
    /* The idle task keeps the ready mask nonzero. */
    unsigned priority = 31u - __builtin_clz(scheduler.ready_mask);
    scheduler.selected = advance(&task_lists.ready[priority]);
    interrupt_unlock();
    return true;
}

/* Publish the incoming task before acknowledging the software IRQ. */
void scheduler_switched(void)
{
    scheduler.running = scheduler.selected;
    SWI_CLEAR = 1;
}

void scheduler_yield(void)
{
    critical_enter();
    /* SWI 0 saves the outgoing context after interrupts are unmasked. */
    if (scheduler_select() && scheduler.selected != scheduler.running)
        __asm__ volatile("swi 0" ::: "memory");
    interrupt_unlock();
}

void scheduler_suspend(void)
{
    /* The corresponding resume releases this nested interrupt mask. */
    critical_enter();
    scheduler.suspend_depth++;
}

bool scheduler_resume(void)
{
    bool yielded = false;
    if (!--scheduler.suspend_depth && scheduler.task_count) {
        Task *task = NULL;
        while (task_lists.pending.count) {
            task = first(&task_lists.pending);
            list_remove(&task->event);
            list_remove(&task->state);
            make_ready(task);
            if (task->priority >= scheduler.running->priority)
                scheduler.yield_pending = 1;
        }
        if (task)
            update_deadline();

        unsigned elapsed = scheduler.deferred_ticks;
        if (elapsed) {
            do {
                if (scheduler_tick())
                    scheduler.yield_pending = 1;
            } while (--elapsed);
            scheduler.deferred_ticks = 0;
        }
        if (scheduler.yield_pending) {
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
    if (scheduler.suspend_depth) {
        scheduler.deferred_ticks++;
    } else {
        uint32_t now = ++scheduler.ticks;
        if (!now) {
            TaskList *expired = task_lists.delayed;
            task_lists.delayed = task_lists.after_wrap;
            task_lists.after_wrap = expired;
            scheduler.tick_wraps++;
            update_deadline();
        }
        if (now >= scheduler.next_deadline) {
            critical_enter();
            while (task_lists.delayed->count) {
                Task *task = first(task_lists.delayed);
                if (task->state.link.key > now)
                    break;
                list_remove(&task->state);
                if (task->event.list)
                    list_remove(&task->event);
                make_ready(task);
                if (task->priority >= scheduler.running->priority)
                    reschedule = true;
            }
            update_deadline();
            interrupt_unlock();
        }
        if (task_lists.ready[task_current()->priority].count > 1)
            reschedule = true;
    }
    return reschedule || scheduler.yield_pending;
}

static void delay_current(uint32_t duration, bool allow_forever)
{
    uint32_t now = scheduler.ticks;
    task_current()->delay_aborted = 0;
    critical_enter();
    if (!list_remove(&task_current()->state))
        scheduler.ready_mask &= ~(1u << task_current()->priority);
    interrupt_unlock();

    if (allow_forever && duration == UINT32_MAX) {
        list_append(&task_lists.suspended, &task_current()->state);
        return;
    }
    uint32_t deadline = now + duration;
    task_current()->state.link.key = deadline;
    if (deadline < now) {
        list_insert(task_lists.after_wrap, &task_current()->state);
    } else {
        list_insert(task_lists.delayed, &task_current()->state);
        if (deadline < scheduler.next_deadline)
            scheduler.next_deadline = deadline;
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
    if (scheduler.suspend_depth) {
        list_append(&task_lists.pending, &task->event);
    } else {
        list_remove(&task->state);
        make_ready(task);
    }
    interrupt_unlock();

    bool preempt = task->priority > task_current()->priority;
    if (preempt)
        scheduler.yield_pending = 1;
    update_deadline();
    return preempt;
}

void timeout_start(Timeout *timer)
{
    timer->wraps = scheduler.tick_wraps;
    timer->start = scheduler.ticks;
}

bool timeout_expired(Timeout *timer, uint32_t *remaining)
{
    critical_enter();
    uint32_t now = scheduler.ticks;
    bool expired = false;
    if (task_current()->delay_aborted) {
        task_current()->delay_aborted = 0;
        expired = true;
    } else if (*remaining != UINT32_MAX) {
        uint32_t elapsed = now - timer->start;
        if ((scheduler.tick_wraps != timer->wraps && now >= timer->start) ||
            elapsed >= *remaining) {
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
    Task *start = advance(list);
    Task *task;
    do {
        task = advance(list);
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
        task = find_in_list(&task_lists.ready[i - 1], name);
    if (!task)
        task = find_in_list(task_lists.delayed, name);
    if (!task)
        task = find_in_list(task_lists.after_wrap, name);
    if (!task)
        task = find_in_list(&task_lists.suspended, name);
    if (!task)
        task = find_in_list(&task_lists.terminated, name);
    scheduler_resume();
    return task;
}

static void remove_ready(Task *task)
{
    if (!list_remove(&task->state) && !task_lists.ready[task->priority].count)
        scheduler.ready_mask &= ~(1u << task->priority);
}

void scheduler_inherit(Task *owner)
{
    critical_enter();
    if (owner && owner->priority < task_current()->priority) {
        unsigned priority = task_current()->priority;
        /* An event group may own the sort key while its high bit is set. */
        if (!(owner->event.link.key & (1u << 31)))
            owner->event.link.key = PRIORITIES - priority;
        if (owner->state.list == &task_lists.ready[owner->priority]) {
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
        list_init(&task_lists.ready[i]);
    list_init(&task_lists.delays[0]);
    list_init(&task_lists.delays[1]);
    list_init(&task_lists.pending);
    list_init(&task_lists.terminated);
    list_init(&task_lists.suspended);
    task_lists.delayed = &task_lists.delays[0];
    task_lists.after_wrap = &task_lists.delays[1];
}

void scheduler_add(Task *task)
{
    critical_enter();
    scheduler.task_count++;
    if (!task_current()) {
        scheduler.running = task;
        if (scheduler.task_count == 1)
            init_lists();
    } else if (!scheduler.started && task_current()->priority <= task->priority) {
        scheduler.running = task;
    }
    task->sequence = ++scheduler.sequence;
    make_ready(task);
    interrupt_unlock();

    if (scheduler.started && task_current()->priority < task->priority)
        scheduler_yield();
}

void scheduler_remove(Task *task)
{
    critical_enter();
    remove_ready(task);
    if (task->event.list)
        list_remove(&task->event);
    scheduler.sequence++;
    if (task == scheduler.running) {
        list_append(&task_lists.terminated, &task->state);
        scheduler.deleted++;
        if (scheduler.started)
            scheduler_yield();
    } else {
        scheduler.task_count--;
        task_release(task);
        update_deadline();
    }
    interrupt_unlock();
}
