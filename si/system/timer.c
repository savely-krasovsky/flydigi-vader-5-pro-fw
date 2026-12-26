#include "system/timer.h"
#include "reconstruction/initial.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include "system/timer_list.h"

uint8_t timer_high_idle(void)
{
    return runtime.timers.high.next == &runtime.timers.high;
}

Timer *high_timer_create(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    return timer_create(argument, callback, ms, once, true);
}

uint16_t timer_enqueue(ListHead *head, Timer *timer)
{
    if (!timer)
        return 0;
    interrupt_lock();
    timer_assign_id(timer, head);
    uint16_t id = timer->id;
    timer_append(timer, head);
    interrupt_unlock();
    return id;
}

uint16_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    return timer_enqueue(&runtime.timers.high, high_timer_create(argument, callback, ms, once));
}

uint16_t timer_high_once(void *argument, TimerCallback callback, uint32_t ms)
{
    return timer_high_add(argument, callback, ms, 1);
}

uint16_t timer_high_poll(TimerCallback callback)
{
    trace_caller();
    return timer_high_add(NULL, callback, HIGH_TICK_MS, 0);
}

void timer_high_cancel(uint16_t id)
{
    timer_mark_cancelled(&runtime.timers.high, id);
}

static void dispatch(ListHead *head)
{
    ListHead *link = head->next;
    while (link != head) {
        Timer *timer = (Timer *)link;
        link = link->next;
        if (!timer->cancelled) {
            if ((int32_t)runtime.high_ticks < (int32_t)timer->deadline)
                continue;
            interrupt_unlock();
            if (timer->callback)
                timer->callback(timer->argument);
            interrupt_lock();
            if (!timer->once) {
                timer->deadline = runtime.high_ticks + timer->interval / HIGH_TICK_MS;
                continue;
            }
        }
        interrupt_unlock();
        timer_remove(timer);
        interrupt_lock();
    }
}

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
    dispatch(&runtime.timers.high);
    dispatch(&runtime.timers.user);
    interrupt_unlock();
}
