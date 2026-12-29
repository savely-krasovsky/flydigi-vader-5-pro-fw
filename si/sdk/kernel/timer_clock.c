#include "kernel/timer_clock.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/clock.h"
#include "kernel/timer.h"
#include "kernel/timer_list.h"
#include "kernel/timer_state.h"

TimerClock timer_clock;

TimerQueues timer_queues = {
    .high = {&timer_queues.high, &timer_queues.high},
    .normal = {&timer_queues.normal, &timer_queues.normal},
    .user = {&timer_queues.user, &timer_queues.user},
};
volatile uint32_t high_ticks = 10;

/* The dividers in the order of their codes in the control register, which does
 * not go up. The first one with a usable period is taken. */
static const unsigned timer_divisors[] = {1,   4,    16,   64,    2,   8,    32,   128,
                                          256, 1024, 4096, 16384, 512, 2048, 8192, 32768};

unsigned timer_setup(void)
{
    /* If no divider fits, the last period stays and the code is 16. */
    enum { MIN_COUNT = 0x100, MAX_COUNT = 0x7fff };
    unsigned period;
    uint8_t index;
    for (index = 0; index < sizeof timer_divisors / sizeof *timer_divisors; index++) {
        unsigned cycles = clk_get("timer") / 1000 * HIGH_TICK_MS;
        period = cycles / timer_divisors[index];
        if (period > MIN_COUNT && period < MAX_COUNT)
            break;
    }
    timer_clock.prescaler = index;
    timer_clock.period = period;
    TIMER1->count = 0;
    TIMER1->period = period;
    return (index << TIMER_PRESCALE_SHIFT) | TIMER_FROM_CRYSTAL | TIMER_COUNT;
}

INTERRUPT void timer_clock_irq(void)
{
    TIMER1->control |= TIMER_CLEAR;
    timer_clock.subsecond++;
    high_ticks++;
    timer_high_dispatch();
    if (timer_clock.countdown)
        timer_clock.countdown--;
    uint32_t subsecond = timer_clock.subsecond;
    if (subsecond % (TICK_MS / HIGH_TICK_MS) == 0)
        timer_clock.centiseconds++;
    if (subsecond == 1000 / HIGH_TICK_MS)
        timer_clock.subsecond = 0;
}

/* The interrupt of the timer counts down. */
void timer_clock_delay(unsigned ticks)
{
    timer_clock.countdown = ticks;
    while (timer_clock.countdown) {
    }
}
