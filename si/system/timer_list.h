#ifndef SI_TIMER_LIST_H
#define SI_TIMER_LIST_H

#include "base/list.h"
#include "system/interrupt.h"
#include "reconstruction/initial.h"
#include "system/timer.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    ListHead link;
    TimerCallback callback;
    void *argument;
    const char *task;
    uint32_t deadline;
    unsigned interval : 24;
    unsigned cancelled : 1;
    unsigned once : 1;
    uint16_t id;
    volatile uint8_t posting;
    uint8_t allocated;
} Timer;

_Static_assert(sizeof(Timer) == 32 && offsetof(Timer, callback) == 8, "timer callback");
_Static_assert(offsetof(Timer, deadline) == 20 && offsetof(Timer, id) == 28 &&
                   offsetof(Timer, posting) == 30 && offsetof(Timer, allocated) == 31,
               "timer allocation");

#define FOR_EACH_TASK_TIMER(link)                                                                  \
    for (ListHead *link = runtime.timers.normal.next; link != &runtime.timers.normal;              \
         link = link->next)

void timer_cancel_pending(uint16_t id);
uint16_t schedule_task_timer(void *argument, TimerCallback callback, uint32_t ms, unsigned once);
Timer *high_timer_create(void *argument, TimerCallback callback, uint32_t ms, unsigned once);
void timer_assign_id(Timer *timer, ListHead *head);
bool timer_release_slot(Timer *timer);
void timer_remove(Timer *timer);
void timer_append(Timer *timer, ListHead *head);
void timer_unlink(ListHead *entry);

static inline void timer_mark_cancelled(ListHead *head, uint16_t id)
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

#endif
