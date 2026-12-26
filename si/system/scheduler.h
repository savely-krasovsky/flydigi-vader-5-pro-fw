#ifndef SI_SCHEDULER_H
#define SI_SCHEDULER_H

#include "system/context.h"
#include "system/task.h"
#include <stdbool.h>

/* The interrupt port reads running and selected directly. The two delay
 * lists exchange roles each time the 32-bit tick counter wraps. */
typedef struct {
    volatile unsigned task_count;
    Task *volatile running;
    volatile unsigned started;
    unsigned sequence;
    volatile unsigned ready_mask;
    volatile unsigned deleted;
    volatile unsigned suspend_depth;
    volatile uint32_t next_deadline, ticks;
    volatile unsigned yield_pending, deferred_ticks;
    volatile uint32_t tick_wraps;
    Task *volatile selected;
} Scheduler;

typedef struct {
    TaskList ready[PRIORITIES];
    TaskList delays[2];
    TaskList pending, terminated, suspended;
    TaskList *volatile delayed, *volatile after_wrap;
} TaskLists;

_Static_assert(sizeof(Scheduler) == 52 &&
                   offsetof(Scheduler, running) == SCHEDULER_RUNNING_OFFSET &&
                   offsetof(Scheduler, selected) == 48,
               "context switch");
_Static_assert(offsetof(Scheduler, ready_mask) == 16 && offsetof(Scheduler, ticks) == 32,
               "scheduler clocks");
_Static_assert(sizeof(TaskLists) == 268 && offsetof(TaskLists, pending) == 200 &&
                   offsetof(TaskLists, delayed) == 260,
               "task lists");

extern Scheduler scheduler;
extern TaskLists task_lists;

typedef struct {
    uint32_t wraps, start;
} Timeout;

_Static_assert(sizeof(Timeout) == 8 && offsetof(Timeout, start) == 4, "timeout");

void scheduler_add(Task *task);
void scheduler_remove(Task *task);
void scheduler_suspend(void);
bool scheduler_resume(void);
bool scheduler_tick(void);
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
