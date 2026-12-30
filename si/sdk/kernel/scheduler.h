#ifndef SI_SCHEDULER_H
#define SI_SCHEDULER_H

#include "kernel/list.h"
#include "kernel/task.h"
#include <stdbool.h>

enum { TASK_NAME_SIZE = configMAX_TASK_NAME_LEN, PRIORITIES = configMAX_PRIORITIES };

typedef enum { TASK_DYNAMIC, TASK_STATIC_STACK, TASK_STATIC } TaskAllocation;

/* A blocked task can wait for a queue and for a timeout at the same time. */
struct Task {
    StackType_t *stack_pointer;
    unsigned stack_words;
    char name[TASK_NAME_SIZE];
    TaskNode state, event;
    unsigned priority;
    StackType_t *stack;
    unsigned sequence, trace_id;
    unsigned base_priority, mutexes;
    BaseType_t (*tag)(void *);
    uint8_t allocation, delay_aborted;
};

_Static_assert(offsetof(Task, stack_pointer) == 0, "context switch stack");
_Static_assert(sizeof(Task) == 92 && offsetof(Task, name) == 8, "task header");
_Static_assert(offsetof(Task, state) == 20 && offsetof(Task, event) == 40, "task lists");
_Static_assert(offsetof(Task, priority) == 60 && offsetof(Task, stack) == 64, "task scheduling");
_Static_assert(offsetof(Task, base_priority) == 76 && offsetof(Task, mutexes) == 80 &&
                   offsetof(Task, tag) == 84 && offsetof(Task, delay_aborted) == 89,
               "task wait state");

enum { CORE_COUNT = 1 };
extern Task *volatile CurrentTCB[CORE_COUNT];
extern Task *volatile highCurrentTCB[CORE_COUNT];

typedef struct {
    uint32_t wraps, start;
} Timeout;

_Static_assert(sizeof(Timeout) == 8 && offsetof(Timeout, start) == 4, "timeout");

BaseType_t xTaskGetSchedulerState(void);
BaseType_t xTaskRemoveFromEventList(const TaskList *events);
void *pvTaskIncrementMutexHeldCount(void);
void vTaskMissedYield(void);
/* Supply a strict prototype for portmacro.h, as for the IRQ primitives. */
void vPortYield(void); // NOLINT(readability-redundant-declaration)
void scheduler_add(Task *task);
void task_release(Task *task);
void vTaskSuspendAll(void);
BaseType_t xTaskResumeAll(void);
BaseType_t xTaskIncrementTick(void);
int xTaskSwitchContext(void);
/* Take the time of the next delay to end from the list. */
void update_deadline(void);
void delay_current(uint32_t duration, bool allow_forever);
void vTaskPlaceOnEventList(TaskList *events, uint32_t ticks);
void vTaskPriorityInherit(void *holder);
BaseType_t xTaskPriorityDisinherit(void *holder);
void vTaskSetTimeOutState(Timeout *timer);
BaseType_t xTaskCheckForTimeOut(Timeout *timer, uint32_t *remaining);

#endif
