#include "base/jieli.h"
#include "kernel/timer.h"
#include "kernel/timer_list.h"
#include "kernel/timer_state.h"
#include "kernel/trace.h"
#include "system/timer.h"

static Timer *new_high_timer(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = timer_new(argument, callback, ms, once);
    if (!timer)
        return NULL;
    timer->deadline = usr_jiffies + ms / HIGH_TICK_MS;
    timer_assign_owner(timer);
    return timer;
}

uint32_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = new_high_timer(argument, callback, ms, once);
    return timer ? timer_enqueue(timer, &timer_queues.high) : 0;
}

uint16_t usr_timer_add(void *argument, TimerCallback callback, uint32_t ms, uint8_t priority)
{
    trace_caller();
    if (priority)
        return (uint16_t)timer_high_add(argument, callback, ms, 0);
    Timer *timer = new_high_timer(argument, callback, ms, 0);
    return timer ? timer_enqueue(timer, &timer_queues.user) : 0;
}

void usr_timer_del(uint16_t id)
{
    timer_mark_cancelled(&timer_queues.high, id);
}

void timer_user_cancel(uint16_t id)
{
    timer_mark_cancelled(&timer_queues.user, id);
}

uint8_t timer_high_idle(void)
{
    return timer_queues.high.next == &timer_queues.high;
}
