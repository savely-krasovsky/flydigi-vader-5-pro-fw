#include "system/task_timer.h"
#include "reconstruction/initial.h"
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
    timer_assign_id(timer, &runtime.timers.normal);
    uint16_t id = timer->id;
    timer_append(timer, &runtime.timers.normal);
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

#define FOR_EACH_TASK_TIMER(link)                                                                  \
    for (ListHead *link = runtime.timers.normal.next; link != &runtime.timers.normal;              \
         link = link->next)

void timer_modify(uint16_t id, uint32_t ms)
{
    interrupt_lock();
    FOR_EACH_TASK_TIMER(link)
    {
        Timer *timer = (Timer *)link;
        if (timer->id != id)
            continue;
        timer->interval = ms;
        timer->deadline = runtime.jiffies + ms / TICK_MS;
        break;
    }
    interrupt_unlock();
    semaphore_post(&controller.timer_ready);
}

void timer_restart(uint16_t id)
{
    interrupt_lock();
    FOR_EACH_TASK_TIMER(link)
    {
        Timer *timer = (Timer *)link;
        if (timer->id != id)
            continue;
        timer->deadline = runtime.jiffies + timer->interval / TICK_MS;
        break;
    }
    interrupt_unlock();
    semaphore_post(&controller.timer_ready);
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

/* Keep the timer task and its local release path in the SDK timer section. */
#pragma code_seg(".text.system.timer.task")
#include "system/timer_release.h"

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
                timer->deadline = runtime.jiffies + timer->interval / TICK_MS;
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
    ListHead *head = &runtime.timers.normal;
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
        } else if ((int32_t)runtime.jiffies >= (int32_t)timer->deadline) {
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
            semaphore_wait(&controller.timer_ready, 0);
        } else {
            int32_t wait = next - runtime.jiffies;
            if (wait > 0)
                semaphore_wait(&controller.timer_ready, wait);
            else
                semaphore_wait(&controller.timer_ready, 2);
        }
    }
}
