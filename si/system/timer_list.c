#include "system/timer_list.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/tick.h"
#include "system/timer_allocate.h"
#include "system/trace.h"
#include "system/task_timer.h"
#include "system/message.h"

Timer timer_pool[2];

/* The system timer section keeps list insertion, task timers and
 * high-priority timers in the same short-call range. */
#pragma code_seg(".text.system.timer.create")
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

#pragma code_seg()

/* These BR23 timer routines share short calls between the two list
 * helpers, the release path and the first dispatch loop. */
#pragma code_seg(".text.system.timer.remove")
#include "system/timer_release.h"

void timer_unlink(ListHead *entry)
{
    ListHead *next = entry->next, *previous = entry->previous;
    next->previous = previous;
    previous->next = next;
}

bool timer_release_slot(Timer *timer)
{
    uintptr_t address = (uintptr_t)timer;
    if (address < (uintptr_t)timer_pool || address >= (uintptr_t)timer_pool + sizeof timer_pool)
        return false;
    timer->allocated = 0;
    return true;
}

void timer_remove(Timer *timer)
{
    timer_release(timer);
}

/* Both lists run in Timer 1 interrupt context. Save the next entry
 * before unlocking for a callback or disposing of the current timer. */
#define DISPATCH_TIMERS(queue)                                                                     \
    do {                                                                                           \
        ListHead *head = &(queue);                                                                 \
        ListHead *link = head->next;                                                               \
        while (link != head) {                                                                     \
            Timer *timer = (Timer *)link;                                                          \
            link = link->next;                                                                     \
            if (!timer->cancelled) {                                                               \
                if ((int32_t)runtime.high_ticks < (int32_t)timer->deadline)                        \
                    continue;                                                                      \
                interrupt_unlock();                                                                \
                if (timer->callback)                                                               \
                    timer->callback(timer->argument);                                              \
                interrupt_lock();                                                                  \
                if (!timer->once) {                                                                \
                    timer->deadline = runtime.high_ticks + timer->interval / HIGH_TICK_MS;         \
                    continue;                                                                      \
                }                                                                                  \
            }                                                                                      \
            interrupt_unlock();                                                                    \
            timer_remove(timer);                                                                   \
            interrupt_lock();                                                                      \
        }                                                                                          \
    } while (0)

/* Link-time high-priority timers precede the dynamically allocated lists.
 * This board has no static registrations. */
typedef struct {
    TimerCallback callback;
    void *argument;
    uint32_t interval, deadline;
} StaticTimer;

_Static_assert(sizeof(StaticTimer) == 16 && offsetof(StaticTimer, deadline) == 12,
               "BR23 static timer");
extern StaticTimer static_hi_timer_begin[], static_hi_timer_end[];

void timer_high_dispatch(void)
{
    for (StaticTimer *timer = static_hi_timer_begin; timer < static_hi_timer_end; ++timer) {
        if ((int32_t)runtime.high_ticks < (int32_t)timer->deadline)
            continue;
        if (timer->callback)
            timer->callback(timer->argument);
        timer->deadline = runtime.high_ticks + timer->interval / HIGH_TICK_MS;
    }
    interrupt_lock();
    DISPATCH_TIMERS(runtime.timers.high);
    DISPATCH_TIMERS(runtime.timers.user);
    interrupt_unlock();
}
