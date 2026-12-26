#include "system/timer.h"
#include "reconstruction/initial.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include "system/timer_list.h"
#include "system/timer_allocate.h"

#pragma code_seg(".text.system.timer.create")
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
    timer->deadline = runtime.high_ticks + ms / HIGH_TICK_MS;
    timer_assign_owner(timer, callback);
    return timer;
}

uint32_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = high_timer_create(argument, callback, ms, once);
    if (!timer)
        return 0;
    interrupt_lock();
    timer_assign_id(timer, &runtime.timers.high);
    uint16_t id = timer->id;
    timer_append(timer, &runtime.timers.high);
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
    timer_mark_cancelled(&runtime.timers.high, id);
}

#pragma code_seg()

uint32_t timer_high_once(void *argument, TimerCallback callback, uint32_t ms)
{
    return timer_high_add(argument, callback, ms, 1);
}

uint8_t timer_high_idle(void)
{
    ListHead *head = &runtime.timers.high;
    if (head->next != head)
        return 0;
    return 1;
}
