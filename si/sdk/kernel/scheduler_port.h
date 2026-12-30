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

/* The software interrupt that switches the tasks waits for the end of the
 * outermost lock. */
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

/* The caller holds the interrupt lock. */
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
        vListInsertEnd(&ready_lists[queued->priority], &queued->state);                            \
    } while (0)

#endif
