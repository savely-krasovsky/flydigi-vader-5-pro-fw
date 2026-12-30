#ifndef SI_SCHEDULER_H
#define SI_SCHEDULER_H

#include "kernel/task.h"
#include <stdbool.h>

enum { CORE_COUNT = 1 };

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
void scheduler_remove(Task *task);
void vTaskSuspendAll(void);
BaseType_t xTaskResumeAll(void);
unsigned scheduler_tick(void);
bool scheduler_select(void);
void scheduler_switched(void);
/* Take the time of the next delay to end from the list. */
void update_deadline(void);
void delay_current(uint32_t duration, bool allow_forever);
void vTaskPlaceOnEventList(TaskList *events, uint32_t ticks);
void vTaskPriorityInherit(void *holder);
BaseType_t xTaskPriorityDisinherit(void *holder);
void vTaskSetTimeOutState(Timeout *timer);
BaseType_t xTaskCheckForTimeOut(Timeout *timer, uint32_t *remaining);

#endif
