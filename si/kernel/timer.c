#include "kernel/timer.h"
#include "kernel/interrupt.h"
#include "kernel/timer_allocate.h"
#include "kernel/timer_list.h"
#include "kernel/timer_queues.h"
#include "kernel/trace.h"

Timer *high_timer_create(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer;
    if (!timer_reserve(&timer)) {
        timer = malloc(sizeof(Timer));
        if (!timer)
            return NULL;
    }
    timer->argument = argument;
    timer->callback = callback;
    timer->interval = ms;
    timer->cancelled = 0;
    timer->posting = 0;
    timer->once = once;
    timer->deadline = high_ticks + ms / HIGH_TICK_MS;
    timer_assign_owner(timer, callback);
    return timer;
}

uint32_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = high_timer_create(argument, callback, ms, once);
    if (!timer)
        return 0;
    interrupt_lock();
    timer_assign_id(timer, &timer_queues.high);
    uint16_t id = timer->id;
    timer_append(timer, &timer_queues.high);
    interrupt_unlock();
    return id;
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
