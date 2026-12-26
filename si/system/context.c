#include "system/context.h"
#include "system/interrupt.h"
#include "system/tick.h"

_Noreturn void context_start(void)
{
    tick_start();
    interrupt_register(IRQ_SWITCH, 0, context_irq);
    context_enter();
}
