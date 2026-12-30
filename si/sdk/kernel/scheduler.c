#include "kernel/scheduler.h"
#include "driver/br23.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"

/* Move the round-robin cursor past the sentinel before reading an owner. */
#define NEXT_TASK(target, list)                                                                    \
    do {                                                                                           \
        TaskList *queue = (list);                                                                  \
        queue->cursor = queue->cursor->next;                                                       \
        if (queue->cursor == &queue->end)                                                          \
            queue->cursor = queue->cursor->next;                                                   \
        (target) = ((TaskNode *)queue->cursor)->task;                                              \
    } while (0)

KERNEL_RAM(core) void update_deadline(void)
{
    next_deadline = delayed_tasks->count ? FIRST_TASK(delayed_tasks)->state.link.key : UINT32_MAX;
}

/* Make every task ready whose delay ends by now. Returns whether one of them
 * has to run. */
static KERNEL_RAM(core) bool end_delays(uint32_t now)
{
    bool reschedule = false;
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
        uxListRemove(&task->state);
        if (task->event.list)
            uxListRemove(&task->event);
        MAKE_READY(task);
        if (task->priority >= running_tasks[0]->priority)
            reschedule = true;
    }
    local_irq_enable();
    return reschedule;
}

KERNEL_RAM(core) unsigned scheduler_tick(void)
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
        if (now >= next_deadline && end_delays(now))
            reschedule = 1;
        Task *current;
        READ_CURRENT(current);
        if (ready_lists[current->priority].count > 1)
            reschedule = 1;
    }
    if (yield_pending)
        reschedule = 1;
    return reschedule;
}

KERNEL_RAM(core) bool scheduler_select(void)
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
    local_irq_enable();
    return true;
}

/* Soundbox queues use the SI port so the software interrupt waits until
 * the outermost interrupt lock has been released. */
KERNEL_RAM(core) void vPortYield(void)
{
    critical_enter();
    if (scheduler_select() && running_tasks[0] != selected_tasks[0])
        __asm__ volatile("swi 0" ::: "memory");
    local_irq_enable();
}

KERNEL_RAM(core) void vTaskMissedYield(void)
{
    yield_pending = 1;
}

KERNEL_RAM(core) BaseType_t xTaskGetSchedulerState(void)
{
    enum { SUSPENDED, NOT_STARTED, RUNNING };
    if (!scheduler_running)
        return NOT_STARTED;
    return suspend_depth ? SUSPENDED : RUNNING;
}

KERNEL_RAM(core) void *pvTaskIncrementMutexHeldCount(void)
{
    Task *owner;
    READ_CURRENT(owner);
    if (owner) {
        READ_CURRENT(owner);
        owner->mutexes++;
    }
    READ_CURRENT(owner);
    return owner;
}

KERNEL_RAM(core) BaseType_t xTaskRemoveFromEventList(const TaskList *events)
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
    local_irq_enable();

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

/* Publish the incoming task before acknowledging the software IRQ. */
void scheduler_switched(void)
{
    running_tasks[0] = selected_tasks[0];
    SOFT_CLEAR_PENDING = 1;
}

KERNEL_RAM(core) void vTaskSuspendAll(void)
{
    /* The corresponding resume releases this nested interrupt mask. */
    critical_enter();
    suspend_depth++;
}

KERNEL_RAM(core) BaseType_t xTaskResumeAll(void)
{
    bool yielded = false;
    kernel_assert(suspend_depth != 0);
    suspend_depth--;
    if (!suspend_depth && task_count) {
        Task *task = NULL;
        while (pending_ready.count) {
            task = FIRST_TASK(&pending_ready);
            uxListRemove(&task->event);
            uxListRemove(&task->state);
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
            vPortYield();
            yielded = true;
        }
    }
    local_irq_enable();
    return yielded;
}

/* A search walks the round-robin cursor, including one wrap past the
 * first task. This also changes the next selection at that priority. */
static KERNEL_RAM(core) Task *find_in_list(TaskList *list, const char *name)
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

KERNEL_RAM(core) Task *task_find(const char *name)
{
    vTaskSuspendAll();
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
    xTaskResumeAll();
    return task;
}

#define REMOVE_READY(task)                                                                         \
    do {                                                                                           \
        Task *const queued = (task);                                                               \
        if (!uxListRemove(&queued->state) && !ready_lists[queued->priority].count)                 \
            ready_mask &= ~(1u << queued->priority);                                               \
    } while (0)

/* The high bit of the sort key of an event says that the key has another use. */
enum { EVENT_KEY_IN_USE = 1u << 31 };

KERNEL_RAM(core) void vTaskPriorityInherit(void *holder)
{
    Task *owner = holder;
    critical_enter();
    if (owner) {
        unsigned priority = owner->priority;
        Task *current;
        READ_CURRENT(current);
        if (priority < current->priority) {
            if (!(owner->event.link.key & EVENT_KEY_IN_USE)) {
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
    local_irq_enable();
}

KERNEL_RAM(core) BaseType_t xTaskPriorityDisinherit(void *holder)
{
    Task *owner = holder;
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
    local_irq_enable();
    return true;
}

static KERNEL_RAM(core) void init_lists(void)
{
    for (unsigned i = 0; i < PRIORITIES; i++)
        vListInitialise(&ready_lists[i]);
    vListInitialise(&delay_bank_a);
    vListInitialise(&delay_bank_b);
    vListInitialise(&pending_ready);
    vListInitialise(&terminated_tasks);
    vListInitialise(&suspended_tasks);
    delayed_tasks = &delay_bank_a;
    overflow_tasks = &delay_bank_b;
}

KERNEL_RAM(core) void vTaskSetTimeOutState(Timeout *timer)
{
    STAMP_TIMEOUT(timer);
}

KERNEL_RAM(core) BaseType_t xTaskCheckForTimeOut(Timeout *timer, uint32_t *remaining)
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
        bool wrapped = tick_wraps != timer->wraps && now >= timer->start;
        expired = wrapped || now - timer->start >= *remaining;
        if (!expired) {
            *remaining -= now - timer->start;
            vTaskSetTimeOutState(timer);
        }
    }
    local_irq_enable();
    return expired;
}

/* The caller has suspended the scheduler, but an interrupt can still run between
 * list updates. Each access to the current task takes its own mask. */
KERNEL_RAM(core) void delay_current(uint32_t duration, bool allow_forever)
{
    uint32_t now = scheduler_ticks;
    Task *task;
    READ_CURRENT(task);
    task->delay_aborted = 0;
    critical_enter();
    READ_CURRENT(task);
    if (!uxListRemove(&task->state)) {
        READ_CURRENT(task);
        ready_mask &= ~(1u << task->priority);
    }
    local_irq_enable();

    if (allow_forever && duration == UINT32_MAX) {
        READ_CURRENT(task);
        vListInsertEnd(&suspended_tasks, &task->state);
        return;
    }
    uint32_t deadline = now + duration;
    READ_CURRENT(task);
    task->state.link.key = deadline;
    bool overflow = deadline < now;
    TaskList *list = overflow ? overflow_tasks : delayed_tasks;
    READ_CURRENT(task);
    vListInsert(list, &task->state);
    if (!overflow && deadline < next_deadline)
        next_deadline = deadline;
}

KERNEL_RAM(core) void vTaskPlaceOnEventList(TaskList *events, uint32_t ticks)
{
    Task *task;
    READ_CURRENT(task);
    vListInsert(events, &task->event);
    delay_current(ticks, true);
}

KERNEL_RAM(core) void scheduler_add(Task *task)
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
    local_irq_enable();

    if (scheduler_running) {
        READ_CURRENT(current);
        if (current->priority < task->priority)
            vPortYield();
    }
}

KERNEL_RAM(core) void scheduler_remove(Task *task)
{
    critical_enter();
    if (!task)
        READ_CURRENT(task);
    uintptr_t identity = (uintptr_t)task;
    REMOVE_READY(task);
    if (task->event.list)
        uxListRemove(&task->event);
    task_sequence++;
    if (identity == (uintptr_t)running_tasks[0]) {
        vListInsertEnd(&terminated_tasks, &task->state);
        deleted_count++;
    } else {
        task_count--;
        task_release(task);
        update_deadline();
    }
    if (scheduler_running && identity == (uintptr_t)running_tasks[0]) {
        kernel_assert(!suspend_depth);
        vPortYield();
    }
    local_irq_enable();
}
