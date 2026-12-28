#include "kernel/task_timer.h"
#include "kernel/interrupt.h"
#include "kernel/message.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "kernel/timer_clock_state.h"
#include "kernel/timer_list.h"
#include "kernel/timer_queues.h"
#include "kernel/timer_release.h"
#include "kernel/trace.h"

static void task_timer_remove(Timer *timer)
{
    timer_release(timer);
}

static void post_timer(Timer *timer)
{
    timer->posting = 1;
    interrupt_unlock();
    /* The SDK reserves four words but submits only the three callback fields. */
    uint32_t args[4];
    args[0] = (uintptr_t)timer->callback;
    args[1] = 1;
    args[2] = (uintptr_t)timer->argument;
    MessageResult result = task_post(timer->task, MESSAGE_CALLBACK | timer->id, 3, args);
    timer->posting = 0;

    switch (result) {
        case MESSAGE_OK:
            if (timer->once)
                task_timer_remove(timer);
            else
                timer->deadline = jiffies + timer->interval / TICK_MS;
            break;
        case MESSAGE_NO_TASK:
        case MESSAGE_NO_QUEUE:
            /* Leave the timer due even if the fallback post succeeds. */
            timer->task = core_name;
            task_post(core_name, MESSAGE_CALLBACK | timer->id, 3, args);
            break;
        case MESSAGE_FULL:
            break;
        default:
            task_timer_remove(timer);
            break;
    }
    interrupt_lock();
}

static uint32_t dispatch_timers(void)
{
    interrupt_lock();
    ListHead *head = &timer_queues.normal;
    ListHead *link = head->next;
    while (link != head) {
        Timer *timer = (Timer *)link;
        link = link->next;
        if (timer->cancelled) {
            timer_unlink(&timer->link);
            if (!timer_release_slot(timer)) {
                interrupt_unlock();
                free(timer);
                interrupt_lock();
            }
        } else if ((int32_t)jiffies >= (int32_t)timer->deadline) {
            post_timer(timer);
        }
    }

    uint32_t earliest = UINT32_MAX;
    for (link = head->next; link != head; link = link->next) {
        Timer *timer = (Timer *)link;
        if (earliest > timer->deadline)
            earliest = timer->deadline;
    }
    interrupt_unlock();
    return earliest;
}

void timer_task(void)
{
    for (;;) {
        uint32_t next = dispatch_timers();
        if (next == UINT32_MAX) {
            semaphore_wait(&timer_clock.ready, 0);
        } else {
            int32_t wait = next - jiffies;
            if (wait > 0)
                semaphore_wait(&timer_clock.ready, wait);
            else
                semaphore_wait(&timer_clock.ready, 2);
        }
    }
}

void timer_modify(uint16_t id, uint32_t ms)
{
    interrupt_lock();
    FOR_EACH_TASK_TIMER(link)
    {
        Timer *timer = (Timer *)link;
        if (timer->id != id)
            continue;
        timer->interval = ms;
        timer->deadline = jiffies + ms / TICK_MS;
        break;
    }
    interrupt_unlock();
    semaphore_post(&timer_clock.ready);
}

void timer_restart(uint16_t id)
{
    interrupt_lock();
    FOR_EACH_TASK_TIMER(link)
    {
        Timer *timer = (Timer *)link;
        if (timer->id != id)
            continue;
        timer->deadline = jiffies + timer->interval / TICK_MS;
        break;
    }
    interrupt_unlock();
    semaphore_post(&timer_clock.ready);
}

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
    timer_mark_cancelled(&timer_queues.user, id);
}

/* Cancellation waits for an in-flight post, then removes the queued
 * callback. The timer task releases the record on its next pass. */
void timer_cancel_pending(uint16_t id)
{
    interrupt_lock();
    ListHead *head = &timer_queues.normal;
    for (ListHead *link = head->next; link != head; link = link->next) {
        Timer *timer = (Timer *)link;
        if (timer->id != id)
            continue;
        interrupt_unlock();
        while (timer->posting)
            task_delay(1);
        interrupt_lock();
        timer->cancelled = 1;
        break;
    }
    interrupt_unlock();
    const char *name = task_current_name();
    task_cancel(name ? name : core_name, MESSAGE_CALLBACK | id);
    semaphore_post(&timer_clock.ready);
}

void timer_cancel_once(uint16_t id)
{
    timer_cancel_pending(id);
}
