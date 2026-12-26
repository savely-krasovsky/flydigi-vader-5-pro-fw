#include "system/timer_clock.h"
#include "reconstruction/initial.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include "system/task_timer.h"
#include "system/timer.h"

/* Timer 1 encodes its divider in bits 4..7. The hardware order is not
 * monotonic, so stop at the first usable period in register order. */
static const unsigned timer_divisors[] = {1,   4,    16,   64,    2,   8,    32,   128,
                                          256, 1024, 4096, 16384, 512, 2048, 8192, 32768};

static INTERRUPT void timer_clock_irq(void)
{
    TIMER1->control |= 1u << 14;
    controller.subsecond++;
    runtime.high_ticks++;
    timer_high_dispatch();
    if (controller.countdown)
        controller.countdown--;
    uint32_t subsecond = controller.subsecond;
    if (subsecond % (TICK_MS / HIGH_TICK_MS) == 0)
        controller.centiseconds++;
    if (subsecond == 1000 / HIGH_TICK_MS)
        controller.subsecond = 0;
}

void timer_clock_stop(void)
{
    TIMER1->control = 0;
}

static unsigned timer_setup(void)
{
    /* The hardware search excludes both endpoints. If all divisors
     * miss, the counter retains the last period and index becomes 16. */
    enum { MIN_COUNT = 0x100, MAX_COUNT = 0x7fff };
    unsigned period = 0;
    uint8_t index;
    for (index = 0; index < sizeof timer_divisors / sizeof *timer_divisors; index++) {
        unsigned cycles = clock_rate("timer") / 1000 * HIGH_TICK_MS;
        period = cycles / timer_divisors[index];
        if (period > MIN_COUNT && period < MAX_COUNT)
            break;
    }
    controller.timer_prescaler = index;
    controller.timer_period = period;
    TIMER1->count = 0;
    TIMER1->period = period;
    return (index << 4) | 9;
}

void timer_clock_restart(void)
{
    TIMER1->control = timer_setup();
}

void timer_clock_start(void)
{
    semaphore_create(&controller.timer_ready, 0);
    task_launch(timer_task, timer_name);
    unsigned control = timer_setup();
    interrupt_register(IRQ_TIMER1, 3, timer_clock_irq);
    TIMER1->control = control;
}
