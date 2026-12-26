#include "system/timer.h"
#include "reconstruction/initial.h"
#include "system/timer_list.h"

/* The board installs an empty periodic callback on the user list.
 * Only the high-priority list vetoes sleep. */
static void user_tick(void *argument)
{
    (void)argument;
}

#pragma code_seg(".text.system.timer")
void timer_user_start(void)
{
    Timer *timer = high_timer_create(NULL, user_tick, HIGH_TICK_MS, 0);
    if (!timer)
        return;
    interrupt_lock();
    timer_assign_id(timer, &runtime.timers.user);
    timer_append(timer, &runtime.timers.user);
    interrupt_unlock();
}

uint8_t timer_high_idle(void)
{
    ListHead *head = &runtime.timers.high;
    if (head->next != head)
        return 0;
    return 1;
}
