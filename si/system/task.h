#ifndef SI_TASK_H
#define SI_TASK_H

#include "system/list.h"

enum { TASK_NAME_SIZE = 12, PRIORITIES = 8 };

typedef void (*TaskEntry)(void);
typedef enum { TASK_DYNAMIC, TASK_STATIC_STACK, TASK_STATIC } TaskAllocation;

/* SI stores the name before the two list nodes. A blocked task can be
 * waiting on a queue and a timeout at the same time. */
struct Task {
    uint32_t *stack_pointer;
    unsigned stack_words;
    char name[TASK_NAME_SIZE];
    TaskNode state, event;
    unsigned priority;
    uint32_t *stack;
    unsigned sequence, trace_id;
    unsigned base_priority, mutexes;
    uint32_t notification;
    uint8_t allocation, delay_aborted;
};

_Static_assert(offsetof(Task, stack_pointer) == 0, "context switch stack");
_Static_assert(sizeof(Task) == 92 && offsetof(Task, name) == 8, "task header");
_Static_assert(offsetof(Task, state) == 20 && offsetof(Task, event) == 40, "task lists");
_Static_assert(offsetof(Task, priority) == 60 && offsetof(Task, stack) == 64, "task scheduling");
_Static_assert(offsetof(Task, base_priority) == 76 && offsetof(Task, mutexes) == 80 &&
                   offsetof(Task, delay_aborted) == 89,
               "task wait state");

int task_create(TaskEntry entry, const char *name, unsigned words, unsigned priority,
                Task **handle);
int task_spawn(TaskEntry entry, unsigned priority, uint16_t words, unsigned queue_bytes,
               const char *name);
void task_release(Task *task);
void task_delete(const char *name);
Task *task_current(void);
Task *task_find(const char *name);
void task_delay(unsigned ticks);

#endif
