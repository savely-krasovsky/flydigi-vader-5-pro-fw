#include "kernel/idle.h"
#include "kernel/stack.h"
#include "kernel/scheduler_port.h"

/* Keep the task accessors with the RAM-resident idle loop. The power
 * manager queries the same tick estimate used by the scheduler. */
KERNEL_RAM(idle) uint32_t *stack_base(Task *task)
{
    return task->stack;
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
