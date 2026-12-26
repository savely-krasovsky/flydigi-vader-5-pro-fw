#include "system/context.h"
#include "system/interrupt.h"
#include "system/scheduler.h"
#include "system/stack.h"
#include "system/tick.h"

_Noreturn void context_start(void)
{
    tick_start();
    interrupt_register(IRQ_SWITCH, 0, context_irq);
    __builtin_pi32v2_cli();
    stack_activate(scheduler.running);
    context_enter(scheduler.running->stack_pointer);
}
