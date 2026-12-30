#include "kernel/idle.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"

static char idle_name[] = "IDLE";

KERNEL_RAM(idle) uint32_t idle_ticks(void)
{
    unsigned ready = ready_mask;
    critical_enter();
    Task *current = CurrentTCB[0];
    local_irq_enable();
    /* Bit zero stands for the idle priority. Another bit means that a higher
     * priority is ready, or a second task of the idle priority. */
    if (current->priority | ((ready | ready_lists[0].count) & ~1u))
        return 0;
    return next_deadline - scheduler_ticks;
}

/* A task cannot free the stack on which it is still running. Keep the
 * scheduler suspended across reclamation. The nested critical section
 * protects the list only. */
static KERNEL_RAM(idle) void reclaim_tasks(void)
{
    while (deleted_count) {
        vTaskSuspendAll();
        if (terminated_tasks.count) {
            critical_enter();
            TaskNode *node = (TaskNode *)terminated_tasks.end.next;
            Task *task = node->task;
            uxListRemove(&task->state);
            task_count--;
            deleted_count--;
            local_irq_enable();
            task_release(task);
        }
        xTaskResumeAll();
    }
}

static KERNEL_RAM(idle) void idle_run(void *arg)
{
    (void)arg;
    for (;;) {
        reclaim_tasks();
        if (ready_lists[0].count > 1)
            vPortYield();

        vApplicationIdleHook();

        /* A tick or wakeup can shorten the idle period before the
         * scheduler is suspended. Only the second check commits to sleep. */
        if (idle_ticks() >= configEXPECTED_IDLE_TIME_BEFORE_SLEEP) {
            vTaskSuspendAll();
            kernel_assert(next_deadline >= scheduler_ticks);
            TickType_t ticks = idle_ticks();
            if (ticks >= configEXPECTED_IDLE_TIME_BEFORE_SLEEP)
                portSUPPRESS_TICKS_AND_SLEEP(ticks);
            xTaskResumeAll();
        }
    }
}

KERNEL_RAM(idle) void vTaskStartScheduler(void)
{
    if (xTaskCreate(idle_run, idle_name, configMINIMAL_STACK_SIZE, NULL, 0, &idle_task) != pdPASS)
        return;
    next_deadline = UINT32_MAX;
    scheduler_running = 1;
    scheduler_ticks = 0;
    suspend_depth = 0;
    vMainConfigureTimerForRunTimeStats();
    xPortStartScheduler();
}

KERNEL_RAM(idle) void vTaskStepTick(TickType_t ticks)
{
    kernel_assert(scheduler_ticks + ticks <= next_deadline);
    scheduler_ticks += ticks;
}

KERNEL_RAM(idle) eSleepModeStatus eTaskConfirmSleepModeStatus(void)
{
    eSleepModeStatus state = eStandardSleep;
    if (pending_ready.count || yield_pending)
        state = eAbortSleep;
    else if (suspended_tasks.count == task_count - 1)
        state = eNoTasksWaitingTimeout;
    return state;
}

KERNEL_RAM(idle) TickType_t xGetExpectedIdleTime(void)
{
    return idle_ticks();
}
