#include "system/tick.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "driver/power.h"
#include "system/idle.h"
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

volatile uint8_t tick_paused;
typedef struct {
    volatile uint32_t cycles;
    uint32_t count;
} SleepTimer;

_Static_assert(sizeof(SleepTimer) == 8 && offsetof(SleepTimer, count) == 4, "sleep timer");
static SleepTimer sleep_timer;

void tick_pause(void *context, uint32_t usec)
{
    (void)context;
    (void)usec;
    tick_paused = 1;
    sleep_timer.count = TICK_TIMER->count;
    TICK_TIMER->control = CLEAR;
}

void tick_resume(void *context, uint32_t usec)
{
    (void)context;
    enum { SECOND_US = 1000000, TICK_US = SECOND_US / TICKS_PER_SECOND };
    if (usec != POWER_FOREVER) {
        uint32_t elapsed = usec / TICK_US;
        idle_advance(elapsed);
        jiffies += elapsed;
        /* SI stores the remainder, then overwrites it using the full
         * duration. The 32-bit product wraps before the division. */
        sleep_timer.cycles = usec % TICK_US;
        sleep_timer.cycles = clock_rate("sys") * usec / SECOND_US;
    }
    uint32_t period = clock_rate("sys") / TICKS_PER_SECOND - 1;
    uint32_t count = sleep_timer.count + sleep_timer.cycles;
    if (count <= period)
        TICK_TIMER->count = count;
    TICK_TIMER->period = period;
    TICK_TIMER->control = CLEAR | START;
    tick_paused = 0;
}
