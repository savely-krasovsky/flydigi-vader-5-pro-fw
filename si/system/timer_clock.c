#include "system/timer_clock.h"
#include "reconstruction/initial.h"
#include "driver/br23.h"
#include "system/timer_clock_config.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include "system/task_timer.h"
#include "system/timer.h"

/* Timer 1 encodes its divider in bits 4..7. The hardware order is not
 * monotonic, so stop at the first usable period in register order. */
const unsigned timer_divisors[] = {1,   4,    16,   64,    2,   8,    32,   128,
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

void timer_clock_start(void)
{
    semaphore_create(&controller.timer_ready, 0);
    task_launch(timer_task, catalog.timer_name);
    unsigned control = timer_setup();
    interrupt_register(IRQ_TIMER1, 3, timer_clock_irq);
    TIMER1->control = control;
}
