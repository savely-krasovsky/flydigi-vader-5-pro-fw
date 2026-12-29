#include "kernel/task_timer.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "kernel/message.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "kernel/timer_list.h"
#include "kernel/timer_state.h"
#include "kernel/trace.h"
#include "system/os/os_api.h"

static void post_timer(Timer *timer)
{
    timer->posting = 1;
    interrupt_unlock();
    enum { CALL_WORDS = 3 };
    int args[CALL_WORDS] = {(intptr_t)timer->callback, 1, (intptr_t)timer->argument};
    MessageResult result =
        os_taskq_post_type(timer->task, MESSAGE_CALLBACK | timer->id, CALL_WORDS, args);
    timer->posting = 0;

    switch (result) {
        case MESSAGE_OK:
            if (timer->once)
                timer_remove(timer);
            else
                timer->deadline = jiffies + timer->interval / TICK_MS;
            break;
        case MESSAGE_NO_TASK:
        case MESSAGE_NO_QUEUE:
            /* Leave the timer due even if the fallback post succeeds. */
            timer->task = core_name;
            os_taskq_post_type(core_name, MESSAGE_CALLBACK | timer->id, CALL_WORDS, args);
            break;
        case MESSAGE_FULL:
            break;
        default:
            timer_remove(timer);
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
    /* A timer that is still due could not be posted. */
    enum { RETRY_TICKS = 2 };
    for (;;) {
        uint32_t next = dispatch_timers();
        if (next == UINT32_MAX) {
            semaphore_wait(&timer_clock.ready, 0);
        } else {
            int32_t wait = (int32_t)(next - jiffies);
            semaphore_wait(&timer_clock.ready, wait > 0 ? wait : RETRY_TICKS);
        }
    }
}

void timer_modify(uint16_t id, uint32_t ms)
{
    interrupt_lock();
    Timer *timer = timer_find(&timer_queues.normal, id);
    if (timer) {
        timer->interval = ms;
        timer->deadline = jiffies + ms / TICK_MS;
    }
    interrupt_unlock();
    semaphore_post(&timer_clock.ready);
}

void timer_restart(uint16_t id)
{
    interrupt_lock();
    Timer *timer = timer_find(&timer_queues.normal, id);
    if (timer)
        timer->deadline = jiffies + timer->interval / TICK_MS;
    interrupt_unlock();
    semaphore_post(&timer_clock.ready);
}

static uint16_t schedule(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer = timer_new(argument, callback, ms, once);
    if (!timer)
        return 0;
    timer->deadline = jiffies + ms / TICK_MS;
    timer_assign_owner(timer);
    uint16_t id = timer_enqueue(timer, &timer_queues.normal);
    semaphore_post(&timer_clock.ready);
    return id;
}

uint16_t timer_add(void *argument, TimerCallback callback, uint32_t ms)
{
    trace_caller();
    return schedule(argument, callback, ms, 0);
}

uint16_t timer_once(void *argument, TimerCallback callback, uint32_t ms)
{
    enum { MIN_MS = 3 };
    if (ms < MIN_MS)
        ms = MIN_MS;
    trace_caller();
    return schedule(argument, callback, ms, 1);
}

void timer_set_argument(uint16_t id, void *argument)
{
    interrupt_lock();
    Timer *timer = timer_find(&timer_queues.normal, id);
    if (timer)
        timer->argument = argument;
    interrupt_unlock();
}

uint32_t timer_high_once(void *argument, TimerCallback callback, uint32_t ms)
{
    return timer_high_add(argument, callback, ms, 1);
}

void timer_user_cancel(uint16_t id)
{
    timer_mark_cancelled(&timer_queues.user, id);
}

/* Wait for a post in progress, then remove the call from the mailbox. The
 * timer task frees the record on its next pass. */
static void cancel(uint16_t id)
{
    interrupt_lock();
    Timer *timer = timer_find(&timer_queues.normal, id);
    if (timer) {
        interrupt_unlock();
        while (timer->posting)
            os_time_dly(1);
        interrupt_lock();
        timer->cancelled = 1;
    }
    interrupt_unlock();
    const char *name = task_current_name();
    task_cancel(name ? name : core_name, MESSAGE_CALLBACK | id);
    semaphore_post(&timer_clock.ready);
}

void timer_cancel(uint16_t id)
{
    cancel(id);
}

void timer_cancel_once(uint16_t id)
{
    cancel(id);
}
