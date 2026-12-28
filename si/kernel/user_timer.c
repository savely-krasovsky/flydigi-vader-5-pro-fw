#include "kernel/timer.h"
#include "kernel/timer_list.h"
#include "kernel/timer_queues.h"

/* The board installs an empty periodic callback on the user list.
 * Only the high-priority list vetoes sleep. */
static void user_tick(void *argument)
{
    (void)argument;
}
void timer_user_start(void)
{
    Timer *timer = high_timer_create(NULL, user_tick, HIGH_TICK_MS, 0);
    if (!timer)
        return;
    interrupt_lock();
    timer_assign_id(timer, &timer_queues.user);
    timer_append(timer, &timer_queues.user);
    interrupt_unlock();
}

uint8_t timer_high_idle(void)
{
    ListHead *head = &timer_queues.high;
    if (head->next != head)
        return 0;
    return 1;
}
