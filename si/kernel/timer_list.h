#ifndef SI_TIMER_LIST_H
#define SI_TIMER_LIST_H

#include "base/list.h"
#include "kernel/timer.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

/* Get a record from the pool or the heap. The caller sets the deadline, then
 * calls timer_assign_owner() and timer_enqueue(). */
Timer *timer_new(void *argument, TimerCallback callback, uint32_t ms, unsigned once);
void timer_assign_owner(Timer *timer);
/* Returns the id, which is unique in the queue. */
uint16_t timer_enqueue(Timer *timer, ListHead *head);
/* Returns false if the record is from the heap and the caller has to free it. */
bool timer_release_slot(Timer *timer);
void timer_remove(Timer *timer);
void timer_unlink(ListHead *entry);

/* The caller holds the interrupt lock. */
Timer *timer_find(ListHead *head, uint16_t id);
void timer_mark_cancelled(ListHead *head, uint16_t id);

/* The timers of SYS_HI_TIMER_ADD, from data.ld. */
extern StaticTimer static_hi_timer_begin[], static_hi_timer_end[];

void timer_high_dispatch(void);

void timer_clock_start(void);

#endif
