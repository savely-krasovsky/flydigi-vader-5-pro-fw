#include "kernel/timer_clock.h"
#include "driver/br23.h"
#include "driver/clock_lookup.h"
#include "kernel/timer.h"
#include "kernel/timer_clock_config.h"
#include "kernel/timer_clock_state.h"
#include "kernel/timer_list.h"
#include "kernel/timer_queues.h"

TimerClock timer_clock;

TimerQueues timer_queues = {
    .high = {&timer_queues.high, &timer_queues.high},
    .normal = {&timer_queues.normal, &timer_queues.normal},
    .user = {&timer_queues.user, &timer_queues.user},
};
volatile uint32_t high_ticks = 10;

/* Timer 1 encodes its divider in bits 4..7. The hardware order is not
 * monotonic, so stop at the first usable period in register order. */
const unsigned timer_divisors[] = {1,   4,    16,   64,    2,   8,    32,   128,
                                   256, 1024, 4096, 16384, 512, 2048, 8192, 32768};

unsigned timer_setup(void)
{
    /* The hardware search excludes both endpoints. If all divisors
     * miss, the counter retains the last period and index becomes 16. */
    enum { MIN_COUNT = 0x100, MAX_COUNT = 0x7fff };
    unsigned period;
    uint8_t index;
    for (index = 0; index < sizeof timer_divisors / sizeof *timer_divisors; index++) {
        unsigned cycles = clock_lookup("timer") / 1000 * HIGH_TICK_MS;
        period = cycles / timer_divisors[index];
        if (period > MIN_COUNT && period < MAX_COUNT)
            break;
    }
    timer_clock.prescaler = index;
    timer_clock.period = period;
    TIMER1->count = 0;
    TIMER1->period = period;
    return (index << 4) | 9;
}

INTERRUPT void timer_clock_irq(void)
{
    TIMER1->control |= 1u << 14;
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

/* Timer 1 decrements the shared countdown. PA14 stays at each level
 * until the next tick. */
void timer_clock_delay(unsigned ticks)
{
    timer_clock.countdown = ticks;
    while (timer_clock.countdown) {
    }
}
