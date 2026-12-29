#ifndef SI_SCHEDULER_H
#define SI_SCHEDULER_H

#include "kernel/task.h"
#include <stdbool.h>

enum { CORE_COUNT = 1 };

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
void scheduler_switched(void);
/* Take the time of the next delay to end from the list. */
void update_deadline(void);
void delay_current(uint32_t duration, bool allow_forever);
void scheduler_wait(TaskList *events, uint32_t ticks);
void scheduler_inherit(Task *owner);
bool scheduler_release(Task *owner);
void timeout_start(Timeout *timer);
bool timeout_expired(Timeout *timer, uint32_t *remaining);

#endif
