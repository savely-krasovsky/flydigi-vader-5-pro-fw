#include "system/context.h"
#include "system/scheduler_port.h"
#include "system/tick.h"

void scheduler_yield(void)
{
    PORT_YIELD();
}

_Noreturn void context_start(void)
{
    tick_start();
    interrupt_register(IRQ_SWITCH, 0, context_irq);
    context_enter();
}
