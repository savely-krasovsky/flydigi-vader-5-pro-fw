#include "system/tick.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "system/interrupt.h"
#include "system/scheduler.h"

enum { START = 1u, CLEAR = 1u << 6 };

/* The public clock and the scheduler's elapsed time have different
 * starting points. Only the scheduler counter starts at zero. */
volatile uint32_t jiffies = 10;
volatile uint32_t os_ticks;

static INTERRUPT void tick_irq(void)
{
    jiffies++;
    TICK_TIMER->control |= CLEAR;
    os_ticks++;
    if (scheduler_tick())
        scheduler_yield();
}

void tick_stop(void)
{
    TICK_TIMER->control = 0;
}

void tick_restart(void)
{
    TICK_TIMER->count = 0;
    TICK_TIMER->period = clock_rate("sys") / TICKS_PER_SECOND;
    TICK_TIMER->control = START;
}

void tick_start(void)
{
    interrupt_register(IRQ_TICK, 1, tick_irq);
    unsigned rate = clock_rate("sys");
    TICK_TIMER->count = 0;
    TICK_TIMER->period = rate / TICKS_PER_SECOND - 1;
    TICK_TIMER->control = CLEAR | START;
}
