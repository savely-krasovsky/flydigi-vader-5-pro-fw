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
