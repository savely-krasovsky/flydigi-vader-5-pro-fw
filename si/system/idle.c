#include "system/idle.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "system/context.h"
#include "system/interrupt.h"
#include "system/scheduler.h"
#include "system/tick.h"

enum { IDLE_STACK_WORDS = 256, MIN_SLEEP_TICKS = 2, WATCHDOG_CLEAR = 1u << 6 };

static char idle_name[] = "IDLE";
static Task *idle_task;

uint32_t idle_ticks(void)
{
    unsigned ready = scheduler.ready_mask;
    Task *current = task_current();
    if (current->priority || (ready & ~1u) || task_lists.ready[0].count > 1)
        return 0;
    return scheduler.next_deadline - scheduler.ticks;
}

SleepState idle_state(void)
{
    if (task_lists.pending.count || scheduler.yield_pending)
        return SLEEP_ABORT;
    return task_lists.suspended.count == scheduler.task_count - 1 ? SLEEP_INDEFINITE : SLEEP_TIMED;
}

void idle_advance(uint32_t ticks)
{
    scheduler.ticks += ticks;
}

/* A task cannot free the stack on which it is still running. Keep the
 * scheduler suspended across reclamation. The nested critical section
 * protects the list only. */
static void reclaim_tasks(void)
{
    while (scheduler.deleted) {
        scheduler_suspend();
        if (task_lists.terminated.count) {
            critical_enter();
            TaskNode *node = (TaskNode *)task_lists.terminated.end.next;
            Task *task = node->task;
            list_remove(&task->state);
            scheduler.task_count--;
            scheduler.deleted--;
            interrupt_unlock();
            task_release(task);
        }
        scheduler_resume();
    }
}

static void idle_run(void)
{
    for (;;) {
        reclaim_tasks();
        if (task_lists.ready[0].count > 1)
            scheduler_yield();

        /* Wait for an interrupt. The PI32v2 compiler has no working idle builtin. */
        __asm__ volatile("idle" ::: "memory");
        p33_or(P3_WDT_CON, WATCHDOG_CLEAR);
        if (idle_ticks() >= MIN_SLEEP_TICKS) {
            scheduler_suspend();
            if (idle_ticks() >= MIN_SLEEP_TICKS)
                power_sleep();
            scheduler_resume();
        }
    }
}

void scheduler_start(void)
{
    if (task_create(idle_run, idle_name, IDLE_STACK_WORDS, 0, &idle_task) != 1)
        return;
    scheduler.next_deadline = UINT32_MAX;
    scheduler.started = 1;
    scheduler.ticks = 0;
    scheduler.suspend_depth = 0;
    os_ticks = 0;
    context_start();
}
