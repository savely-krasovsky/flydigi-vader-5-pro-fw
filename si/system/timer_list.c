#include "system/timer_list.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/timer_allocate.h"
#include "system/trace.h"
#include "system/task_timer.h"

Timer timer_pool[2];

void timer_assign_id(Timer *timer, ListHead *head)
{
    ListHead *link = head->next;
    while (link != head) {
        if (timer->id == ((Timer *)link)->id) {
            timer->id++;
            link = head->next;
        } else {
            link = link->next;
        }
    }
}

void timer_append(Timer *timer, ListHead *head)
{
    list_insert_tail(&timer->link, head);
}

static Timer *new_task_timer(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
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
    timer->deadline = runtime.jiffies + ms / TICK_MS;
    timer_assign_owner(timer, callback);
    return timer;
}

uint16_t schedule_task_timer(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = new_task_timer(argument, callback, ms, once);
    if (!timer)
        return 0;
    interrupt_lock();
    timer_assign_id(timer, &runtime.timers.normal);
    uint16_t id = timer->id;
    timer_append(timer, &runtime.timers.normal);
    interrupt_unlock();
    semaphore_post(&controller.timer_ready);
    return id;
}

uint16_t timer_once(void *argument, TimerCallback callback, uint32_t ms)
{
    if (ms < 3)
        ms = 3;
    trace_caller();
    return schedule_task_timer(argument, callback, ms, 1);
}
