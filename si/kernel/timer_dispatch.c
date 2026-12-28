#include "kernel/interrupt.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "kernel/task_timer.h"
#include "kernel/timer.h"
#include "kernel/timer_allocate.h"
#include "kernel/timer_clock.h"
#include "kernel/timer_clock_config.h"
#include "kernel/timer_clock_state.h"
#include "kernel/timer_list.h"

#include "kernel/timer_queues.h"
#include "kernel/timer_release.h"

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
                if ((int32_t)high_ticks < (int32_t)timer->deadline)                                \
                    continue;                                                                      \
                interrupt_unlock();                                                                \
                if (timer->callback)                                                               \
                    timer->callback(timer->argument);                                              \
                interrupt_lock();                                                                  \
                if (!timer->once) {                                                                \
                    timer->deadline = high_ticks + timer->interval / HIGH_TICK_MS;                 \
                    continue;                                                                      \
                }                                                                                  \
            }                                                                                      \
            interrupt_unlock();                                                                    \
            timer_remove(timer);                                                                   \
            interrupt_lock();                                                                      \
        }                                                                                          \
    } while (0)

/* Link-time timers run before the dynamic high and user lists. */
extern StaticTimer static_hi_timer_begin[], static_hi_timer_end[];

void timer_high_dispatch(void)
{
    for (StaticTimer *timer = static_hi_timer_begin; timer < static_hi_timer_end; ++timer) {
        if ((int32_t)high_ticks < (int32_t)timer->deadline)
            continue;
        if (timer->callback)
            timer->callback(timer->argument);
        timer->deadline = high_ticks + timer->interval / HIGH_TICK_MS;
    }
    interrupt_lock();
    DISPATCH_TIMERS(timer_queues.high);
    DISPATCH_TIMERS(timer_queues.user);
    interrupt_unlock();
}

void timer_clock_start(void)
{
    semaphore_create(&timer_clock.ready, 0);
    task_launch(timer_task, timer_name);
    unsigned control = timer_setup();
    interrupt_register(IRQ_TIMER1, 3, timer_clock_irq);
    TIMER1->control = control;
}
