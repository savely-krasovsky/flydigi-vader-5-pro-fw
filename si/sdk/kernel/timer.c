#include "kernel/timer.h"
#include "kernel/timer_list.h"
#include "kernel/timer_state.h"
#include "kernel/trace.h"

static Timer *new_high_timer(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = timer_new(argument, callback, ms, once);
    if (!timer)
        return NULL;
    timer->deadline = high_ticks + ms / HIGH_TICK_MS;
    timer_assign_owner(timer);
    return timer;
}

uint32_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = new_high_timer(argument, callback, ms, once);
    return timer ? timer_enqueue(timer, &timer_queues.high) : 0;
}

uint16_t timer_high_poll(TimerCallback callback)
{
    trace_caller();
    return (uint16_t)timer_high_add(NULL, callback, HIGH_TICK_MS, 0);
}

void timer_high_cancel(uint16_t id)
{
    timer_mark_cancelled(&timer_queues.high, id);
}

/* The user queue has a timer that does nothing. It does not keep the board
 * awake, as only the high queue does. */
static void user_tick(void *argument)
{
    (void)argument;
}

void timer_user_start(void)
{
    Timer *timer = new_high_timer(NULL, user_tick, HIGH_TICK_MS, 0);
    if (timer)
        timer_enqueue(timer, &timer_queues.user);
}

uint8_t timer_high_idle(void)
{
    return timer_queues.high.next == &timer_queues.high;
}
