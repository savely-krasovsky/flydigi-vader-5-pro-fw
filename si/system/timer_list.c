#include "system/timer_list.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include "system/tick.h"

static Timer timer_pool[2];

static Timer *allocate_timer(void)
{
    interrupt_lock();
    for (unsigned i = 0; i < sizeof timer_pool / sizeof *timer_pool; i++) {
        if (!timer_pool[i].allocated) {
            timer_pool[i].allocated = 1;
            interrupt_unlock();
            return &timer_pool[i];
        }
    }
    interrupt_unlock();
    return malloc(sizeof(Timer));
}

Timer *timer_create(void *argument, TimerCallback callback, uint32_t ms, unsigned once,
                    bool high_priority)
{
    Timer *timer = allocate_timer();
    if (!timer)
        return NULL;
    timer->argument = argument;
    timer->callback = callback;
    timer->posting = 0;
    timer->interval = ms;
    timer->cancelled = 0;
    timer->once = once;
    timer->deadline =
        high_priority ? runtime.high_ticks + ms / HIGH_TICK_MS : runtime.jiffies + ms / TICK_MS;
    const char *name = task_current_name();
    timer->task = name ? name : core_name;
    /* At sequence wrap the original uses the low half of the callback
     * address as the initial ID, then checks for collisions as usual. */
    uint16_t id = ++controller.timer_id;
    timer->id = id ? id : (uint16_t)(uintptr_t)callback;
    return timer;
}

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
