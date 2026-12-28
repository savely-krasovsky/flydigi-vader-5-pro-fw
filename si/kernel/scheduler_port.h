#ifndef SI_SCHEDULER_PORT_H
#define SI_SCHEDULER_PORT_H

#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/scheduler.h"

/* A task switch can change the running slot at any unmask boundary. Read
 * the slot under a nested mask even if the caller already owns a lock. */
#define READ_CURRENT(task)                                                                         \
    do {                                                                                           \
        critical_enter();                                                                          \
        (task) = running_tasks[0];                                                                 \
        interrupt_unlock();                                                                        \
    } while (0)

/* BR23 requests a software interrupt only for a changed selection. The
 * hardware defers the switch until the outermost interrupt mask is gone. */
#define PORT_YIELD()                                                                               \
    do {                                                                                           \
        critical_enter();                                                                          \
        if (scheduler_select()) {                                                                  \
            for (int cpu = 0; cpu < CORE_COUNT; cpu++) {                                           \
                Task *const next = selected_tasks[cpu];                                            \
                if (running_tasks[cpu] != next)                                                    \
                    __asm__ volatile("swi 0" ::: "memory");                                        \
            }                                                                                      \
        }                                                                                          \
        interrupt_unlock();                                                                        \
    } while (0)

/* Both fields are sampled with interrupts masked. */
#define STAMP_TIMEOUT(timer)                                                                       \
    do {                                                                                           \
        Timeout *const stamp = (timer);                                                            \
        stamp->wraps = tick_wraps;                                                                 \
        stamp->start = scheduler_ticks;                                                            \
    } while (0)

#define FIRST_TASK(list) (((TaskNode *)(list)->end.next)->task)

#define MAKE_READY(task)                                                                           \
    do {                                                                                           \
        Task *const queued = (task);                                                               \
        ready_mask |= 1u << queued->priority;                                                      \
        list_append(&ready_lists[queued->priority], &queued->state);                               \
    } while (0)

void update_deadline(void);
void delay_current(uint32_t duration, bool allow_forever);

#endif
