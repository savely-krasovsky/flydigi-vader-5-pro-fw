#include "system/timer.h"
#include "reconstruction/initial.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include "system/timer_list.h"

uint8_t timer_high_idle(void)
{
    return timer_queues.high.next == &timer_queues.high;
}

static Timer *high_timer_create(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    return timer_create(argument, callback, ms, once, true);
}

static uint16_t schedule(ListHead *head, Timer *timer)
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
    return schedule(&timer_queues.high, high_timer_create(argument, callback, ms, once));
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

/* The board installs an empty periodic callback on the user list.
 * Only the high-priority list vetoes sleep. */
static void user_tick(void *argument)
{
    (void)argument;
}

void timer_user_start(void)
{
    schedule(&timer_queues.user, high_timer_create(NULL, user_tick, HIGH_TICK_MS, 0));
}

static void cancel(ListHead *head, uint16_t id)
{
    interrupt_lock();
    for (ListHead *link = head->next; link != head; link = link->next) {
        Timer *timer = (Timer *)link;
        if (timer->id == id) {
            timer->cancelled = 1;
            break;
        }
    }
    interrupt_unlock();
}

void timer_high_cancel(uint16_t id)
{
    cancel(&timer_queues.high, id);
}

void timer_user_cancel(uint16_t id)
{
    cancel(&timer_queues.user, id);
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

void timer_high_dispatch(void)
{
    interrupt_lock();
    dispatch(&timer_queues.high);
    dispatch(&timer_queues.user);
    interrupt_unlock();
}
