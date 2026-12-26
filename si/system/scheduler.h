#ifndef SI_SCHEDULER_H
#define SI_SCHEDULER_H

#include "system/task.h"
#include <stdbool.h>

/* The BR23 port keeps separate running and selected slots for each core.
 * The context switch publishes a selection after switching task stacks. */
enum { CORE_COUNT = 1 };

extern volatile unsigned task_count;
extern Task *volatile running_tasks[CORE_COUNT];
extern volatile unsigned scheduler_running;
extern unsigned task_sequence;
extern volatile unsigned ready_mask;
extern volatile unsigned deleted_count;
extern volatile unsigned suspend_depth;
extern volatile uint32_t next_deadline;
extern volatile uint32_t scheduler_ticks;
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

typedef struct {
    uint32_t wraps, start;
} Timeout;

_Static_assert(sizeof(Timeout) == 8 && offsetof(Timeout, start) == 4, "timeout");

void scheduler_add(Task *task);
void scheduler_remove(Task *task);
void scheduler_suspend(void);
bool scheduler_resume(void);
unsigned scheduler_tick(void);
bool scheduler_select(void);
void scheduler_yield(void);
void scheduler_switched(void);
void scheduler_wait(TaskList *events, uint32_t ticks);
bool scheduler_wake(TaskList *events);
void scheduler_inherit(Task *owner);
bool scheduler_release(Task *owner);
void timeout_start(Timeout *timer);
bool timeout_expired(Timeout *timer, uint32_t *remaining);

#endif
