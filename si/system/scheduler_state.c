#include "system/scheduler.h"

/* The context switch and the kernel use these individual slots in RAM.
 * The linker checks both banks against the BR23 port ABI. */
volatile unsigned task_count;
Task *volatile running_tasks[CORE_COUNT];
volatile unsigned scheduler_running;
unsigned task_sequence;
volatile unsigned ready_mask;
volatile unsigned deleted_count;
volatile unsigned suspend_depth;
volatile uint32_t next_deadline;
volatile uint32_t scheduler_ticks;
volatile unsigned yield_pending;
volatile unsigned deferred_ticks;
volatile uint32_t tick_wraps;
Task *volatile selected_tasks[CORE_COUNT];
Task *idle_task;

TaskList ready_lists[PRIORITIES];
TaskList delay_bank_a, delay_bank_b;
TaskList pending_ready;
TaskList terminated_tasks;
TaskList suspended_tasks;
TaskList *volatile delayed_tasks;
TaskList *volatile overflow_tasks;
