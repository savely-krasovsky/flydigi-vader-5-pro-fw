#include "system/tick.h"
#include "reconstruction/initial.h"
#include "driver/br23.h"
#include "driver/clock_lookup.h"
#include "driver/clock_plan.h"
#include "driver/power.h"
#include "system/idle.h"
#include "system/interrupt.h"
#include "system/scheduler_port.h"

/* The scheduler counts from zero. Public clocks in runtime start at ten. */
volatile uint32_t os_ticks;

INTERRUPT void tick_irq(void)
{
    runtime.jiffies++;
    TICK_TIMER->control |= TICK_CLEAR;
    os_ticks++;
    if (scheduler_tick())
        PORT_YIELD();
}

void tick_stop(void)
{
    TICK_TIMER->control = 0;
}

void tick_restart(void)
{
    TICK_TIMER->count = 0;
    TICK_TIMER->period = clock_lookup(catalog.literals.system_clock) / TICKS_PER_SECOND;
    TICK_TIMER->control = TICK_ENABLE;
}

CLOCK_CRITICAL_HANDLE_REG(tick, tick_stop, tick_restart);

volatile uint32_t sleep_cycles = 0;
static uint32_t paused_count = 0;
volatile uint8_t tick_paused = 0;

void tick_pause(void *context, uint32_t usec)
{
    (void)context;
    (void)usec;
    tick_paused = 1;
    paused_count = TICK_TIMER->count;
    TICK_TIMER->control = TICK_CLEAR;
}

void idle_advance(uint32_t ticks)
{
    kernel_assert(scheduler_ticks + ticks <= next_deadline);
    scheduler_ticks += ticks;
}

void tick_resume(void *context, uint32_t usec)
{
    (void)context;
    enum { SECOND_US = 1000000, TICK_US = SECOND_US / TICKS_PER_SECOND };
    if (usec != POWER_FOREVER) {
        uint32_t elapsed = usec / TICK_US;
        idle_advance(elapsed);
        runtime.jiffies += elapsed;
        /* SI stores the remainder, then overwrites it using the full
         * duration. The 32-bit product wraps before the division. */
        sleep_cycles = usec % TICK_US;
        sleep_cycles = clock_lookup(catalog.literals.system_clock) * usec / SECOND_US;
    }
    uint32_t period = clock_lookup(catalog.literals.system_clock) / TICKS_PER_SECOND - 1;
    uint32_t count = paused_count + sleep_cycles;
    if (count <= period)
        TICK_TIMER->count = count;
    TICK_TIMER->period = period;
    TICK_TIMER->control = TICK_CLEAR | TICK_ENABLE;
    tick_paused = 0;
}
