#include "system/task_timer.h"
#include "system/timer_list.h"
#include "system/trace.h"

#pragma code_seg(".text.system.timer")
uint16_t timer_add(void *argument, TimerCallback callback, uint32_t ms)
{
    trace_caller();
    return schedule_task_timer(argument, callback, ms, 0);
}

void timer_set_argument(uint16_t id, void *argument)
{
    interrupt_lock();
    FOR_EACH_TASK_TIMER(link)
    {
        Timer *timer = (Timer *)link;
        if (timer->id == id)
            timer->argument = argument;
    }
    interrupt_unlock();
}

void timer_cancel(uint16_t id)
{
    timer_cancel_pending(id);
}

uint32_t timer_high_once(void *argument, TimerCallback callback, uint32_t ms)
{
    return timer_high_add(argument, callback, ms, 1);
}

void timer_user_cancel(uint16_t id)
{
    timer_mark_cancelled(&runtime.timers.user, id);
}
