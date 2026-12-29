#include "kernel/timer_list.h"
#include "driver/br23.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "kernel/task_timer.h"
#include "kernel/timer.h"
#include "kernel/timer_clock.h"
#include "kernel/timer_state.h"

enum { POOL_TIMERS = 2 };

Timer timer_pool[POOL_TIMERS];

/* A callback in an interrupt can create a timer too. */
static bool reserve_slot(Timer **result)
{
    interrupt_lock();
    for (unsigned i = 0; i < POOL_TIMERS; i++) {
        if (!timer_pool[i].allocated) {
            timer_pool[i].allocated = 1;
            interrupt_unlock();
            *result = &timer_pool[i];
            return true;
        }
    }
    interrupt_unlock();
    return false;
}

Timer *timer_new(void *argument, TimerCallback callback, uint32_t ms, unsigned once)
{
    Timer *timer;
    if (!reserve_slot(&timer)) {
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
    return timer;
}

void timer_assign_owner(Timer *timer)
{
    timer->task = task_current_name();
    if (!timer->task)
        timer->task = core_name;
    /* Zero means no timer. On a wrap, start from the address of the callback. */
    uint16_t id = ++timer_clock.next_id;
    if (!id)
        id = (uint16_t)(uintptr_t)timer->callback;
    timer->id = id;
}

static void make_id_unique(Timer *timer, ListHead *head)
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

uint16_t timer_enqueue(Timer *timer, ListHead *head)
{
    interrupt_lock();
    make_id_unique(timer, head);
    uint16_t id = timer->id;
    list_insert_tail(&timer->link, head);
    interrupt_unlock();
    return id;
}

Timer *timer_find(ListHead *head, uint16_t id)
{
    for (ListHead *link = head->next; link != head; link = link->next) {
        Timer *timer = (Timer *)link;
        if (timer->id == id)
            return timer;
    }
    return NULL;
}

void timer_mark_cancelled(ListHead *head, uint16_t id)
{
    interrupt_lock();
    Timer *timer = timer_find(head, id);
    if (timer)
        timer->cancelled = 1;
    interrupt_unlock();
}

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
    interrupt_lock();
    timer_unlink(&timer->link);
    bool pooled = timer_release_slot(timer);
    interrupt_unlock();
    if (!pooled)
        free(timer);
}

/* The caller holds the interrupt lock, which a callback runs without. */
static void dispatch_queue(ListHead *head)
{
    ListHead *link = head->next;
    while (link != head) {
        Timer *timer = (Timer *)link;
        link = link->next;
        if (!timer->cancelled) {
            if ((int32_t)high_ticks < (int32_t)timer->deadline)
                continue;
            interrupt_unlock();
            if (timer->callback)
                timer->callback(timer->argument);
            interrupt_lock();
            if (!timer->once) {
                timer->deadline = high_ticks + timer->interval / HIGH_TICK_MS;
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
    for (StaticTimer *timer = static_hi_timer_begin; timer < static_hi_timer_end; ++timer) {
        if ((int32_t)high_ticks < (int32_t)timer->deadline)
            continue;
        if (timer->callback)
            timer->callback(timer->argument);
        timer->deadline = high_ticks + timer->interval / HIGH_TICK_MS;
    }
    interrupt_lock();
    dispatch_queue(&timer_queues.high);
    dispatch_queue(&timer_queues.user);
    interrupt_unlock();
}

void timer_clock_start(void)
{
    semaphore_create(&timer_clock.ready, 0);
    task_launch(timer_task, timer_name);
    unsigned control = timer_setup();
    interrupt_register(IRQ_TIMER1, 3, timer_clock_irq);
    TIMER1->control = control;
}
