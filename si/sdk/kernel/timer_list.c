#include "kernel/timer_list.h"
#include "base/system_config.h"
#include "driver/br23.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "system/os/os_api.h"
#include "system/task.h"
#include "kernel/task_timer.h"
#include "kernel/timer.h"
#include "kernel/timer_clock.h"
#include "kernel/timer_state.h"
#include "system/timer.h"
#include <stddef.h>

_Static_assert(sizeof(struct static_sys_timer) == 16 &&
                   offsetof(struct static_sys_timer, jiffies) == 12,
               "BR23 static timer");

Timer timer_pool[TIMER_POOL_NUM_CONFIG];

/* A callback in an interrupt can create a timer too. */
static bool reserve_slot(Timer **result)
{
    local_irq_disable();
    for (unsigned i = 0; i < TIMER_POOL_NUM_CONFIG; i++) {
        if (!timer_pool[i].allocated) {
            timer_pool[i].allocated = 1;
            local_irq_enable();
            *result = &timer_pool[i];
            return true;
        }
    }
    local_irq_enable();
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
    timer->task = os_current_task();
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
    local_irq_disable();
    make_id_unique(timer, head);
    uint16_t id = timer->id;
    list_insert_tail(&timer->link, head);
    local_irq_enable();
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
    local_irq_disable();
    Timer *timer = timer_find(head, id);
    if (timer)
        timer->cancelled = 1;
    local_irq_enable();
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
    local_irq_disable();
    timer_unlink(&timer->link);
    bool pooled = timer_release_slot(timer);
    local_irq_enable();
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
            if ((int32_t)usr_jiffies < (int32_t)timer->deadline)
                continue;
            local_irq_enable();
            if (timer->callback)
                timer->callback(timer->argument);
            local_irq_disable();
            if (!timer->once) {
                timer->deadline = usr_jiffies + timer->interval / HIGH_TICK_MS;
                continue;
            }
        }
        local_irq_enable();
        timer_remove(timer);
        local_irq_disable();
    }
}

void timer_high_dispatch(void)
{
    struct static_sys_timer *timer;
    list_for_each_static_hi_timer(timer)
    {
        if ((int32_t)usr_jiffies < (int32_t)timer->jiffies)
            continue;
        if (timer->func)
            timer->func(timer->priv);
        timer->jiffies = usr_jiffies + timer->msec / HIGH_TICK_MS;
    }
    local_irq_disable();
    dispatch_queue(&timer_queues.high);
    dispatch_queue(&timer_queues.user);
    local_irq_enable();
}

void sys_timer_init(void)
{
    semaphore_create(&timer_clock.ready, 0);
    task_create(timer_task, NULL, timer_name);
    unsigned control = timer_setup();
    request_irq(IRQ_TIME1_IDX, 3, timer_clock_irq, 0);
    JL_TIMER1->CON = control;
}
