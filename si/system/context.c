#include "system/context.h"
#include "system/interrupt.h"
#include "system/scheduler.h"
#include "system/tick.h"

void scheduler_yield(void)
{
    critical_enter();
    /* SWI 0 saves the outgoing context after interrupts are unmasked. */
    if (scheduler_select())
        for (unsigned cpu = 0; cpu < CORE_COUNT; cpu++)
            if (running_tasks[cpu] != selected_tasks[cpu])
                __asm__ volatile("swi 0" ::: "memory");
    interrupt_unlock();
}

_Noreturn void context_start(void)
{
    tick_start();
    interrupt_register(IRQ_SWITCH, 0, context_irq);
    context_enter();
}
