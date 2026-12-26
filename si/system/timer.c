#include "system/timer.h"
#include "base/list.h"

static ListHead high_timers = {&high_timers, &high_timers};

uint8_t timer_high_idle(void)
{
    return high_timers.next == &high_timers;
}
