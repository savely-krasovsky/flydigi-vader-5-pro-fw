#include "system/context.h"
#include "driver/br23.h"
#include "driver/clock_lookup.h"
#include "reconstruction/initial.h"
#include "system/interrupt.h"
#include "system/tick.h"

static void tick_start(void)
{
    interrupt_register(IRQ_TICK, 1, tick_irq);
    int rate = clock_lookup(catalog.literals.system_clock);
    TICK_TIMER->count = 0;
    TICK_TIMER->period = rate / TICKS_PER_SECOND - 1;
    TICK_TIMER->control = TICK_CLEAR | TICK_ENABLE;
}

void tick_timer_init(void)
{
    tick_start();
}

_Noreturn void context_start(void)
{
    tick_start();
    interrupt_register(IRQ_SWITCH, 0, context_irq);

    /* The boot stack remains active while the MMU maps the first task.
     * R4 holds the task slot across the call. Restore the 19-word frame
     * made by stack_prepare, including the entry address in RETI. */
    __asm__ volatile("cli\n"
                     "r4 = running_tasks\n"
                     "r0 = [r4]\n"
                     "call stack_activate\n"
                     "r1 = [r4]\n"
                     "r4 = [r1]\n"
                     "sp = r4\n"
                     "{psr, rets, reti} = [sp++]\n"
                     "{r15-r0} = [sp++]\n"
                     "sti\n"
                     "rti\n"
                     "context_panic:" ::
                         : "memory");

    /* The port samples registers on an unexpected RTI fallthrough.
     * Diagnostics are silent in this firmware. */
    uint32_t sample;
#define TRACE(reg) __asm__ volatile("%0 = " #reg : "=r"(sample))
    TRACE(r4);
    TRACE(r5);
    TRACE(r6);
    TRACE(r7);
    TRACE(sp);
    TRACE(usp);
    TRACE(ssp);
    TRACE(reti);
#undef TRACE
    for (;;) {
    }
}
