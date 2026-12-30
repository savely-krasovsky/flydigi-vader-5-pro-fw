/* SI's FreeRTOS tasks.o. The Soundbox build stops with IRQs masked on
 * assertions that return on SI, including a late wake from tickless idle. */
#include "kernel/scheduler.h"
#include "kernel/idle.h"
#include "kernel/interrupt.h"
#include "kernel/stack.h"
#include <stdbool.h>

#define kernel_assert(condition) ((void)(condition))

static char idle_name[] = "IDLE";

/* The reset code copies .os_data from flash. It clears .os_bss. */
#pragma data_seg(".os_data")
static volatile UBaseType_t uxCurrentNumberOfTasks = 0;
Task *volatile CurrentTCB[CORE_COUNT] = {NULL};
static volatile BaseType_t xSchedulerRunning = 0;
static UBaseType_t uxTaskNumber = 0;
static volatile UBaseType_t uxTopReadyPriority = 0;
static volatile UBaseType_t uxDeletedTasksWaitingCleanUp = 0;
static volatile UBaseType_t uxSchedulerSuspended = 0;
static volatile TickType_t xNextTaskUnblockTime = 0;
static volatile TickType_t xTickCount = 0;
static volatile BaseType_t xYieldPending = 0;
static volatile UBaseType_t uxPendedTicks = 0;
static volatile BaseType_t xNumOfOverflows = 0;
Task *volatile highCurrentTCB[CORE_COUNT] = {NULL};
static TaskHandle_t xIdleTaskHandle = NULL;

#pragma bss_seg(".os_bss")
static TaskList pxReadyTasksLists[PRIORITIES];
static TaskList xDelayedTaskList1, xDelayedTaskList2;
static TaskList xPendingReadyList;
static TaskList xTasksWaitingTermination;
static TaskList xSuspendedTaskList;
static TaskList *volatile pxDelayedTaskList;
static TaskList *volatile pxOverflowDelayedTaskList;

#pragma code_seg(".os_code")

/* The running slot can change whenever IRQs are unmasked. Read it under
 * a nested mask even if the caller already holds a lock. */
TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    critical_enter();
    Task *task = CurrentTCB[0];
    local_irq_enable();
    return task;
}

static Task *first_task(const TaskList *list)
{
    return ((TaskNode *)list->end.next)->task;
}

/* A round-robin cursor skips the sentinel, which has no owner. */
static Task *next_task(TaskList *list)
{
    list->cursor = list->cursor->next;
    if (list->cursor == &list->end)
        list->cursor = list->cursor->next;
    return ((TaskNode *)list->cursor)->task;
}

static void make_ready(Task *task)
{
    uxTopReadyPriority |= 1u << task->priority;
    vListInsertEnd(&pxReadyTasksLists[task->priority], &task->state);
}

static void remove_ready(Task *task)
{
    if (!uxListRemove(&task->state) && !pxReadyTasksLists[task->priority].count)
        uxTopReadyPriority &= ~(1u << task->priority);
}

static void prvDeleteTCB(Task *task)
{
    switch (task->allocation) {
        case TASK_STATIC:
            break;
        case TASK_DYNAMIC:
        default:
            vPortVFreeStack(task->stack);
            /* fall through */
        case TASK_STATIC_STACK:
            vPortFree(task);
            break;
    }
}

static void prvResetNextTaskUnblockTime(void)
{
    xNextTaskUnblockTime =
        pxDelayedTaskList->count ? first_task(pxDelayedTaskList)->state.link.key : portMAX_DELAY;
}

/* Make every task ready whose delay ends by now. Returns whether one of them
 * has to run. */
static bool end_delays(TickType_t now)
{
    bool reschedule = false;
    critical_enter();
    for (;;) {
        if (!pxDelayedTaskList->count) {
            xNextTaskUnblockTime = portMAX_DELAY;
            break;
        }
        Task *task = first_task(pxDelayedTaskList);
        TickType_t deadline = task->state.link.key;
        if (now < deadline) {
            xNextTaskUnblockTime = deadline;
            break;
        }
        uxListRemove(&task->state);
        if (task->event.list)
            uxListRemove(&task->event);
        make_ready(task);
        if (task->priority >= CurrentTCB[0]->priority)
            reschedule = true;
    }
    local_irq_enable();
    return reschedule;
}

BaseType_t xTaskIncrementTick(void)
{
    BaseType_t reschedule = pdFALSE;
    if (uxSchedulerSuspended) {
        uxPendedTicks++;
    } else {
        TickType_t now = ++xTickCount;
        if (!now) {
            kernel_assert(pxDelayedTaskList->count == 0);
            TaskList *expired = pxDelayedTaskList;
            pxDelayedTaskList = pxOverflowDelayedTaskList;
            pxOverflowDelayedTaskList = expired;
            xNumOfOverflows = (BaseType_t)((UBaseType_t)xNumOfOverflows + 1);
            prvResetNextTaskUnblockTime();
        }
        if (now >= xNextTaskUnblockTime && end_delays(now))
            reschedule = pdTRUE;
        Task *current = xTaskGetCurrentTaskHandle();
        if (pxReadyTasksLists[current->priority].count > 1)
            reschedule = pdTRUE;
    }
    if (xYieldPending)
        reschedule = pdTRUE;
    return reschedule;
}

int xTaskSwitchContext(void)
{
    if (uxSchedulerSuspended) {
        xYieldPending = 1;
        return false;
    }
    xYieldPending = 0;
    critical_enter();
    /* The idle task keeps the ready mask nonzero. */
    UBaseType_t priority = 31u - __builtin_clz(uxTopReadyPriority);
    highCurrentTCB[0] = next_task(&pxReadyTasksLists[priority]);
    local_irq_enable();
    return true;
}

void vTaskMissedYield(void)
{
    xYieldPending = 1;
}

BaseType_t xTaskGetSchedulerState(void)
{
    enum { SUSPENDED, NOT_STARTED, RUNNING };
    if (!xSchedulerRunning)
        return NOT_STARTED;
    return uxSchedulerSuspended ? SUSPENDED : RUNNING;
}

void *pvTaskIncrementMutexHeldCount(void)
{
    Task *owner = xTaskGetCurrentTaskHandle();
    if (owner) {
        owner = xTaskGetCurrentTaskHandle();
        owner->mutexes++;
    }
    owner = xTaskGetCurrentTaskHandle();
    return owner;
}

BaseType_t xTaskRemoveFromEventList(const TaskList *events)
{
    critical_enter();
    Task *task = first_task(events);
    uxListRemove(&task->event);
    if (uxSchedulerSuspended) {
        vListInsertEnd(&xPendingReadyList, &task->event);
    } else {
        uxListRemove(&task->state);
        make_ready(task);
    }
    local_irq_enable();

    UBaseType_t priority = task->priority;
    Task *current = xTaskGetCurrentTaskHandle();
    bool preempt = false;
    if (priority > current->priority) {
        preempt = true;
        xYieldPending = 1;
    }
    prvResetNextTaskUnblockTime();
    return preempt;
}

void vTaskSuspendAll(void)
{
    /* The corresponding resume releases this nested interrupt mask. */
    critical_enter();
    uxSchedulerSuspended++;
}

BaseType_t xTaskResumeAll(void)
{
    bool yielded = false;
    kernel_assert(uxSchedulerSuspended != 0);
    uxSchedulerSuspended--;
    if (!uxSchedulerSuspended && uxCurrentNumberOfTasks) {
        Task *task = NULL;
        while (xPendingReadyList.count) {
            task = first_task(&xPendingReadyList);
            uxListRemove(&task->event);
            uxListRemove(&task->state);
            make_ready(task);
            if (task->priority >= CurrentTCB[0]->priority)
                xYieldPending = 1;
        }
        if (task)
            prvResetNextTaskUnblockTime();

        UBaseType_t elapsed = uxPendedTicks;
        if (elapsed) {
            do {
                if (xTaskIncrementTick())
                    xYieldPending = 1;
            } while (--elapsed);
            uxPendedTicks = 0;
        }
        if (xYieldPending) {
            vPortYield();
            yielded = true;
        }
    }
    local_irq_enable();
    return yielded;
}

/* A search walks the round-robin cursor, including one wrap past the
 * first task. This also changes the next selection at that priority. */
static Task *prvSearchForNameWithinSingleList(TaskList *list, const char *name)
{
    if (!list->count)
        return NULL;
    Task *start = next_task(list);
    Task *task;
    do {
        task = next_task(list);
        for (unsigned i = 0; i < TASK_NAME_SIZE; i++) {
            if (task->name[i] != name[i])
                break;
            if (!task->name[i])
                return task;
        }
    } while (task != start);
    return NULL;
}

TaskHandle_t xTaskGetHandle(const char *name)
{
    vTaskSuspendAll();
    Task *task;
    unsigned i = PRIORITIES;
    do {
        task = prvSearchForNameWithinSingleList(&pxReadyTasksLists[--i], name);
        if (task)
            break;
    } while (i);
    if (!task)
        task = prvSearchForNameWithinSingleList(pxDelayedTaskList, name);
    if (!task)
        task = prvSearchForNameWithinSingleList(pxOverflowDelayedTaskList, name);
    if (!task)
        task = prvSearchForNameWithinSingleList(&xSuspendedTaskList, name);
    if (!task)
        task = prvSearchForNameWithinSingleList(&xTasksWaitingTermination, name);
    xTaskResumeAll();
    return task;
}

/* The high bit of the sort key of an event says that the key has another use. */
enum { EVENT_KEY_IN_USE = 1u << 31 };

void vTaskPriorityInherit(void *holder)
{
    Task *owner = holder;
    critical_enter();
    if (owner) {
        UBaseType_t priority = owner->priority;
        Task *current = xTaskGetCurrentTaskHandle();
        if (priority < current->priority) {
            if (!(owner->event.link.key & EVENT_KEY_IN_USE)) {
                current = xTaskGetCurrentTaskHandle();
                owner->event.link.key = PRIORITIES - current->priority;
            }
            if (owner->state.list == &pxReadyTasksLists[owner->priority]) {
                remove_ready(owner);
                current = xTaskGetCurrentTaskHandle();
                owner->priority = current->priority;
                make_ready(owner);
            } else {
                current = xTaskGetCurrentTaskHandle();
                owner->priority = current->priority;
            }
        }
    }
    local_irq_enable();
}

BaseType_t xTaskPriorityDisinherit(void *holder)
{
    Task *owner = holder;
    if (!owner)
        return false;
    Task *current = xTaskGetCurrentTaskHandle();
    kernel_assert(owner == current);
    kernel_assert(owner->mutexes);
    if (--owner->mutexes || owner->priority == owner->base_priority)
        return false;
    critical_enter();
    remove_ready(owner);
    owner->priority = owner->base_priority;
    owner->event.link.key = PRIORITIES - owner->priority;
    make_ready(owner);
    local_irq_enable();
    return true;
}

static void prvInitialiseTaskLists(void)
{
    for (unsigned i = 0; i < PRIORITIES; i++)
        vListInitialise(&pxReadyTasksLists[i]);
    vListInitialise(&xDelayedTaskList1);
    vListInitialise(&xDelayedTaskList2);
    vListInitialise(&xPendingReadyList);
    vListInitialise(&xTasksWaitingTermination);
    vListInitialise(&xSuspendedTaskList);
    pxDelayedTaskList = &xDelayedTaskList1;
    pxOverflowDelayedTaskList = &xDelayedTaskList2;
}

void vTaskSetTimeOutState(Timeout *timer)
{
    timer->wraps = xNumOfOverflows;
    timer->start = xTickCount;
}

BaseType_t xTaskCheckForTimeOut(Timeout *timer, TickType_t *remaining)
{
    critical_enter();
    TickType_t now = xTickCount;
    bool expired = false;
    Task *current = xTaskGetCurrentTaskHandle();
    if (current->delay_aborted) {
        current = xTaskGetCurrentTaskHandle();
        current->delay_aborted = 0;
        expired = true;
    } else if (*remaining != portMAX_DELAY) {
        bool wrapped = xNumOfOverflows != timer->wraps && now >= timer->start;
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
static void prvAddCurrentTaskToDelayedList(TickType_t duration, bool allow_forever)
{
    TickType_t now = xTickCount;
    Task *task = xTaskGetCurrentTaskHandle();
    task->delay_aborted = 0;
    critical_enter();
    task = xTaskGetCurrentTaskHandle();
    if (!uxListRemove(&task->state)) {
        task = xTaskGetCurrentTaskHandle();
        uxTopReadyPriority &= ~(1u << task->priority);
    }
    local_irq_enable();

    if (allow_forever && duration == portMAX_DELAY) {
        task = xTaskGetCurrentTaskHandle();
        vListInsertEnd(&xSuspendedTaskList, &task->state);
        return;
    }
    TickType_t deadline = now + duration;
    task = xTaskGetCurrentTaskHandle();
    task->state.link.key = deadline;
    bool overflow = deadline < now;
    TaskList *list = overflow ? pxOverflowDelayedTaskList : pxDelayedTaskList;
    task = xTaskGetCurrentTaskHandle();
    vListInsert(list, &task->state);
    if (!overflow && deadline < xNextTaskUnblockTime)
        xNextTaskUnblockTime = deadline;
}

void vTaskPlaceOnEventList(TaskList *events, TickType_t ticks)
{
    Task *task = xTaskGetCurrentTaskHandle();
    vListInsert(events, &task->event);
    prvAddCurrentTaskToDelayedList(ticks, true);
}

static void prvAddNewTaskToReadyList(Task *task)
{
    critical_enter();
    uxCurrentNumberOfTasks++;
    Task *current = xTaskGetCurrentTaskHandle();
    if (!current) {
        CurrentTCB[0] = task;
        if (uxCurrentNumberOfTasks == 1)
            prvInitialiseTaskLists();
    } else if (!xSchedulerRunning) {
        current = xTaskGetCurrentTaskHandle();
        if (current->priority <= task->priority)
            CurrentTCB[0] = task;
    }
    task->sequence = ++uxTaskNumber;
    make_ready(task);
    local_irq_enable();

    if (xSchedulerRunning) {
        current = xTaskGetCurrentTaskHandle();
        if (current->priority < task->priority)
            vPortYield();
    }
}

void vTaskDelete(TaskHandle_t handle)
{
    Task *task = handle;
    critical_enter();
    if (!task)
        task = xTaskGetCurrentTaskHandle();
    uintptr_t identity = (uintptr_t)task;
    remove_ready(task);
    if (task->event.list)
        uxListRemove(&task->event);
    uxTaskNumber++;
    if (identity == (uintptr_t)CurrentTCB[0]) {
        vListInsertEnd(&xTasksWaitingTermination, &task->state);
        uxDeletedTasksWaitingCleanUp++;
    } else {
        uxCurrentNumberOfTasks--;
        prvDeleteTCB(task);
        prvResetNextTaskUnblockTime();
    }
    if (xSchedulerRunning && identity == (uintptr_t)CurrentTCB[0]) {
        kernel_assert(!uxSchedulerSuspended);
        vPortYield();
    }
    local_irq_enable();
}

BaseType_t xTaskCreate(TaskFunction_t entry, const char *name, uint16_t words, void *arg,
                       UBaseType_t priority, TaskHandle_t *handle)
{
    StackType_t *stack = pvPortVMallocStack(words * sizeof *stack);
    if (!stack)
        return errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY;
    Task *task = pvPortMalloc(sizeof *task);
    if (!task) {
        vPortVFreeStack(stack);
        return errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY;
    }
    task->stack = stack;
    task->allocation = TASK_DYNAMIC;
    task->stack_words = words;
    /* Exception return pops whole words from the PI32v2 stack. */
    uintptr_t top = (uintptr_t)(stack + words - 1);
    top &= ~(_Alignof(StackType_t) - 1u);
    for (unsigned i = 0; i < sizeof task->name; i++) {
        task->name[i] = name[i];
        if (!name[i])
            break;
    }
    task->name[sizeof task->name - 1] = 0;
    if (priority >= PRIORITIES)
        priority = PRIORITIES - 1;
    task->priority = priority;
    task->base_priority = priority;
    task->mutexes = 0;
    task->state.list = NULL;
    task->event.list = NULL;
    task->state.task = task;
    task->event.link.key = PRIORITIES - priority;
    task->event.task = task;
    task->tag = NULL;
    task->delay_aborted = 0;
    task->stack_pointer = pxPortInitialiseStack((StackType_t *)top, entry, arg);
    if (handle)
        *handle = task;
    prvAddNewTaskToReadyList(task);
    return pdPASS;
}

void *uxTaskStack(TaskHandle_t handle)
{
    Task *task = handle;
    return task->stack;
}

char *pcTaskGetName(TaskHandle_t handle)
{
    Task *task = handle;
    if (!task)
        task = xTaskGetCurrentTaskHandle();
    /* The empty slot before startup resolves to the string at RAM offset 8. */
    return (char *)((uintptr_t)task + offsetof(Task, name));
}

void vTaskDelay(TickType_t ticks)
{
    if (ticks) {
        vTaskSuspendAll();
        prvAddCurrentTaskToDelayedList(ticks, false);
        if (xTaskResumeAll())
            return;
    }
    vPortYield();
}

static TickType_t prvGetExpectedIdleTime(void)
{
    UBaseType_t ready = uxTopReadyPriority;
    Task *current = xTaskGetCurrentTaskHandle();
    /* Bit zero stands for the idle priority. Another bit means that a higher
     * priority is ready, or a second task of the idle priority. */
    if (current->priority | ((ready | pxReadyTasksLists[0].count) & ~1u))
        return 0;
    return xNextTaskUnblockTime - xTickCount;
}

/* A task cannot free the stack on which it is still running. Keep the
 * scheduler suspended across reclamation. The nested critical section
 * protects the list only. */
static void prvCheckTasksWaitingTermination(void)
{
    while (uxDeletedTasksWaitingCleanUp) {
        vTaskSuspendAll();
        if (xTasksWaitingTermination.count) {
            critical_enter();
            Task *task = first_task(&xTasksWaitingTermination);
            uxListRemove(&task->state);
            uxCurrentNumberOfTasks--;
            uxDeletedTasksWaitingCleanUp--;
            local_irq_enable();
            prvDeleteTCB(task);
        }
        xTaskResumeAll();
    }
}

static void prvIdleTask(void *arg)
{
    (void)arg;
    for (;;) {
        prvCheckTasksWaitingTermination();
        if (pxReadyTasksLists[0].count > 1)
            vPortYield();

        vApplicationIdleHook();

        /* A tick or wakeup can shorten the idle period before the
         * scheduler is suspended. Only the second check commits to sleep. */
        if (prvGetExpectedIdleTime() >= configEXPECTED_IDLE_TIME_BEFORE_SLEEP) {
            vTaskSuspendAll();
            kernel_assert(xNextTaskUnblockTime >= xTickCount);
            TickType_t ticks = prvGetExpectedIdleTime();
            if (ticks >= configEXPECTED_IDLE_TIME_BEFORE_SLEEP)
                portSUPPRESS_TICKS_AND_SLEEP(ticks);
            xTaskResumeAll();
        }
    }
}

void vTaskStartScheduler(void)
{
    if (xTaskCreate(prvIdleTask, idle_name, configMINIMAL_STACK_SIZE, NULL, 0, &xIdleTaskHandle) !=
        pdPASS)
        return;
    xNextTaskUnblockTime = portMAX_DELAY;
    xSchedulerRunning = 1;
    xTickCount = 0;
    uxSchedulerSuspended = 0;
    vMainConfigureTimerForRunTimeStats();
    xPortStartScheduler();
}

void vTaskStepTick(TickType_t ticks)
{
    kernel_assert(xTickCount + ticks <= xNextTaskUnblockTime);
    xTickCount += ticks;
}

eSleepModeStatus eTaskConfirmSleepModeStatus(void)
{
    eSleepModeStatus state = eStandardSleep;
    if (xPendingReadyList.count || xYieldPending)
        state = eAbortSleep;
    else if (xSuspendedTaskList.count == uxCurrentNumberOfTasks - 1)
        state = eNoTasksWaitingTimeout;
    return state;
}

TickType_t xGetExpectedIdleTime(void)
{
    return prvGetExpectedIdleTime();
}
