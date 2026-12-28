#include "kernel/scheduler_state.h"
#include "kernel/scheduler.h"

/* The BR23 reset image supplies the zeroed scheduler slots.
 * The main BSS clear initializes the lists separately. */
#pragma data_seg(".os_data")
volatile unsigned task_count = 0;
Task *volatile running_tasks[CORE_COUNT] = {NULL};
volatile unsigned scheduler_running = 0;
unsigned task_sequence = 0;
volatile unsigned ready_mask = 0;
volatile unsigned deleted_count = 0;
volatile unsigned suspend_depth = 0;
volatile uint32_t next_deadline = 0;
volatile uint32_t scheduler_ticks = 0;
volatile unsigned yield_pending = 0;
volatile unsigned deferred_ticks = 0;
volatile uint32_t tick_wraps = 0;
Task *volatile selected_tasks[CORE_COUNT] = {NULL};
Task *idle_task = NULL;

#pragma bss_seg(".os_bss")
TaskList ready_lists[PRIORITIES];
TaskList delay_bank_a, delay_bank_b;
TaskList pending_ready;
TaskList terminated_tasks;
TaskList suspended_tasks;
TaskList *volatile delayed_tasks;
TaskList *volatile overflow_tasks;
