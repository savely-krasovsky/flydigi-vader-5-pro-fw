#include "system/timer.h"
#include "reconstruction/initial.h"
#include "system/timer_list.h"

/* The board installs an empty periodic callback on the user list.
 * Only the high-priority list vetoes sleep. */
static void user_tick(void *argument)
{
    (void)argument;
}

void timer_user_start(void)
{
    timer_enqueue(&runtime.timers.user, high_timer_create(NULL, user_tick, HIGH_TICK_MS, 0));
}

void timer_user_cancel(uint16_t id)
{
    timer_mark_cancelled(&runtime.timers.user, id);
}
