#ifndef SI_SCHEDULER_STATE_H
#define SI_SCHEDULER_STATE_H

#include "kernel/list.h"
#include "kernel/scheduler.h"
#include "kernel/task.h"
#include <stdint.h>

extern volatile unsigned task_count;
extern Task *volatile running_tasks[CORE_COUNT];
extern volatile unsigned scheduler_running;
extern unsigned task_sequence;
extern volatile unsigned ready_mask;
extern volatile unsigned deleted_count;
extern volatile unsigned suspend_depth;
extern volatile uint32_t next_deadline;
extern volatile uint32_t scheduler_ticks;
/* Counts from zero with the tasks. jiffies starts at ten with the board. */
extern volatile uint32_t os_ticks;
extern volatile unsigned yield_pending;
extern volatile unsigned deferred_ticks;
extern volatile uint32_t tick_wraps;
extern Task *volatile selected_tasks[CORE_COUNT];
extern Task *idle_task;

/* The active and overflow delay lists exchange roles on tick wrap. */
extern TaskList ready_lists[PRIORITIES];
extern TaskList delay_bank_a, delay_bank_b;
extern TaskList pending_ready;
extern TaskList terminated_tasks;
extern TaskList suspended_tasks;
extern TaskList *volatile delayed_tasks;
extern TaskList *volatile overflow_tasks;

#endif
