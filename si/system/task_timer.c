#include "system/task_timer.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include "system/message.h"
#include "system/task_config.h"
#include "system/tick.h"
#include "system/timer_list.h"

static uint16_t schedule_task_timer(void *argument, TimerCallback callback, uint32_t ms,
                                    unsigned once)
{
    Timer *timer = timer_create(argument, callback, ms, once, false);
    if (!timer)
        return 0;
    interrupt_lock();
    timer_assign_id(timer, &timer_queues.normal);
    uint16_t id = timer->id;
    list_add_tail(&timer->link, &timer_queues.normal);
    interrupt_unlock();
    semaphore_post(&controller.timer_ready);
    return id;
}

uint16_t timer_add(void *argument, TimerCallback callback, uint32_t ms)
{
    return schedule_task_timer(argument, callback, ms, 0);
}

uint16_t timer_once(void *argument, TimerCallback callback, uint32_t ms)
{
    return schedule_task_timer(argument, callback, ms < 3 ? 3 : ms, 1);
}

static Timer *find_timer(uint16_t id)
{
    ListHead *head = &timer_queues.normal;
    for (ListHead *link = head->next; link != head; link = link->next) {
        Timer *timer = (Timer *)link;
        if (timer->id == id)
            return timer;
    }
    return NULL;
}

void timer_modify(uint16_t id, uint32_t ms)
{
    interrupt_lock();
    Timer *timer = find_timer(id);
    if (timer) {
        timer->interval = ms;
        timer->deadline = jiffies + ms / TICK_MS;
    }
    interrupt_unlock();
    semaphore_post(&controller.timer_ready);
}

void timer_restart(uint16_t id)
{
    interrupt_lock();
    Timer *timer = find_timer(id);
    if (timer)
        timer->deadline = jiffies + timer->interval / TICK_MS;
    interrupt_unlock();
    semaphore_post(&controller.timer_ready);
}

void timer_cancel(uint16_t id)
{
    interrupt_lock();
    Timer *timer = find_timer(id);
    if (timer) {
        interrupt_unlock();
        while (timer->posting)
            task_delay(1);
        interrupt_lock();
        timer->cancelled = 1;
    }
    interrupt_unlock();
    const char *name = task_current_name();
    task_cancel(name ? name : core_name, MESSAGE_CALLBACK | id);
    semaphore_post(&controller.timer_ready);
}

void timer_set_argument(uint16_t id, void *argument)
{
    interrupt_lock();
    ListHead *head = &timer_queues.normal;
    for (ListHead *link = head->next; link != head; link = link->next) {
        Timer *timer = (Timer *)link;
        if (timer->id == id)
            timer->argument = argument;
    }
    interrupt_unlock();
}

static void post_timer(Timer *timer)
{
    timer->posting = 1;
    interrupt_unlock();
    uint32_t args[] = {(uintptr_t)timer->callback, 1, (uintptr_t)timer->argument};
    MessageResult result = task_post(timer->task, MESSAGE_CALLBACK | timer->id, 3, args);
    timer->posting = 0;

    if (result == MESSAGE_NO_QUEUE || result == MESSAGE_NO_TASK) {
        /* Fall back to the core queue. The original leaves the timer
         * due, even if this second post succeeds. */
        timer->task = core_name;
        task_post(core_name, MESSAGE_CALLBACK | timer->id, 3, args);
    } else if (result != MESSAGE_FULL) {
        if (result == MESSAGE_OK && !timer->once)
            timer->deadline = jiffies + timer->interval / TICK_MS;
        else
            timer_remove(timer);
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
            timer_unlink(link, timer->link.previous);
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
        if (timer->deadline < earliest)
            earliest = timer->deadline;
    }
    interrupt_unlock();
    if (earliest == UINT32_MAX)
        return 0;
    uint32_t wait = earliest - jiffies;
    return (int32_t)wait < 1 ? 2 : wait;
}

void timer_task(void)
{
    for (;;) {
        uint32_t wait = dispatch_timers();
        semaphore_wait(&controller.timer_ready, wait);
    }
}

void timer_cancel_once(uint16_t id)
{
    timer_cancel(id);
}
