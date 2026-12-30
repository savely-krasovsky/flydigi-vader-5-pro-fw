#include "kernel/idle.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"

enum { IDLE_STACK_WORDS = 256, MIN_SLEEP_TICKS = 2 };

static char idle_name[] = "IDLE";

KERNEL_RAM(idle) uint32_t idle_ticks(void)
{
    unsigned ready = ready_mask;
    critical_enter();
    Task *current = running_tasks[0];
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
        scheduler_suspend();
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
        scheduler_resume();
    }
}

static KERNEL_RAM(idle) void idle_run(void *arg)
{
    (void)arg;
    for (;;) {
        reclaim_tasks();
        if (ready_lists[0].count > 1)
            PORT_YIELD();

        /* Wait for an interrupt. The PI32v2 compiler has no working idle builtin. */
        __asm__ volatile("idle" ::: "memory");
        /* Keep this access in RAM after wakeup. wdt_clear() runs from flash. */
        p33_or_1byte(P3_WDT_CON, WATCHDOG_CLEAR);
        /* A tick or wakeup can shorten the idle period before the
         * scheduler is suspended. Only the second check commits to sleep. */
        if (idle_ticks() >= MIN_SLEEP_TICKS) {
            scheduler_suspend();
            kernel_assert(next_deadline >= scheduler_ticks);
            if (idle_ticks() >= MIN_SLEEP_TICKS)
                power_sleep();
            scheduler_resume();
        }
    }
}

KERNEL_RAM(idle) void scheduler_start(void)
{
    if (xTaskCreate(idle_run, idle_name, IDLE_STACK_WORDS, NULL, 0, &idle_task) != 1)
        return;
    next_deadline = UINT32_MAX;
    scheduler_running = 1;
    scheduler_ticks = 0;
    suspend_depth = 0;
    os_ticks = 0;
    context_start();
}

KERNEL_RAM(idle) void idle_advance(uint32_t ticks)
{
    kernel_assert(scheduler_ticks + ticks <= next_deadline);
    scheduler_ticks += ticks;
}

KERNEL_RAM(idle) SleepState idle_state(void)
{
    SleepState state = SLEEP_TIMED;
    if (pending_ready.count || yield_pending)
        state = SLEEP_ABORT;
    else if (suspended_tasks.count == task_count - 1)
        state = SLEEP_INDEFINITE;
    return state;
}

KERNEL_RAM(idle) uint32_t idle_sleep_ticks(void)
{
    return idle_ticks();
}
