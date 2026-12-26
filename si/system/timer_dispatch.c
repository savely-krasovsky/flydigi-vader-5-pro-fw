#include "system/timer_clock.h"
#include "system/timer_clock_config.h"
#include "system/timer_list.h"
#include "system/timer_allocate.h"
#include "system/task_config.h"
#include "system/task_timer.h"
#include "system/interrupt.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"

/* These BR23 timer routines share short calls between the two list
 * helpers, the release path and the first dispatch loop. */
#pragma code_seg(".text.system.timer")
#include "system/timer_release.h"

void timer_unlink(ListHead *entry)
{
    ListHead *next = entry->next, *previous = entry->previous;
    next->previous = previous;
    previous->next = next;
}

bool timer_release_slot(Timer *timer)
{
    uintptr_t address = (uintptr_t)timer;
    if (address < (uintptr_t)timer_pool || address >= (uintptr_t)timer_pool + sizeof timer_pool)
        return false;
    timer->allocated = 0;
    return true;
}

void timer_remove(Timer *timer)
{
    timer_release(timer);
}

/* Both lists run in Timer 1 interrupt context. Save the next entry
 * before unlocking for a callback or disposing of the current timer. */
#define DISPATCH_TIMERS(queue)                                                                     \
    do {                                                                                           \
        ListHead *head = &(queue);                                                                 \
        ListHead *link = head->next;                                                               \
        while (link != head) {                                                                     \
            Timer *timer = (Timer *)link;                                                          \
            link = link->next;                                                                     \
            if (!timer->cancelled) {                                                               \
                if ((int32_t)runtime.high_ticks < (int32_t)timer->deadline)                        \
                    continue;                                                                      \
                interrupt_unlock();                                                                \
                if (timer->callback)                                                               \
                    timer->callback(timer->argument);                                              \
                interrupt_lock();                                                                  \
                if (!timer->once) {                                                                \
                    timer->deadline = runtime.high_ticks + timer->interval / HIGH_TICK_MS;         \
                    continue;                                                                      \
                }                                                                                  \
            }                                                                                      \
            interrupt_unlock();                                                                    \
            timer_remove(timer);                                                                   \
            interrupt_lock();                                                                      \
        }                                                                                          \
    } while (0)

/* Link-time high-priority timers precede the dynamically allocated lists.
 * This board has no static registrations. */
typedef struct {
    TimerCallback callback;
    void *argument;
    uint32_t interval, deadline;
} StaticTimer;

_Static_assert(sizeof(StaticTimer) == 16 && offsetof(StaticTimer, deadline) == 12,
               "BR23 static timer");
extern StaticTimer static_hi_timer_begin[], static_hi_timer_end[];

void timer_high_dispatch(void)
{
    for (StaticTimer *timer = static_hi_timer_begin; timer < static_hi_timer_end; ++timer) {
        if ((int32_t)runtime.high_ticks < (int32_t)timer->deadline)
            continue;
        if (timer->callback)
            timer->callback(timer->argument);
        timer->deadline = runtime.high_ticks + timer->interval / HIGH_TICK_MS;
    }
    interrupt_lock();
    DISPATCH_TIMERS(runtime.timers.high);
    DISPATCH_TIMERS(runtime.timers.user);
    interrupt_unlock();
}

void timer_clock_start(void)
{
    semaphore_create(&controller.timer_ready, 0);
    task_launch(timer_task, catalog.timer_name);
    unsigned control = timer_setup();
    interrupt_register(IRQ_TIMER1, 3, timer_clock_irq);
    TIMER1->control = control;
}
