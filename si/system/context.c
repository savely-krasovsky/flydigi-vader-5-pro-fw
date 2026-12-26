#include "system/context.h"
#include "system/interrupt.h"
#include "system/scheduler.h"
#include "system/stack.h"
#include "system/tick.h"

/* Run this part on the interrupt stack. Only the entry and return paths
 * need direct access to USP, SSP and the saved interrupt registers. */
uint32_t *context_exchange(uint32_t *saved)
{
    scheduler.running->stack_pointer = saved;
    return stack_switch()->stack_pointer;
}

_Noreturn void context_start(void)
{
    tick_start();
    interrupt_register(IRQ_SWITCH, 0, context_irq);
    __builtin_pi32v2_cli();
    stack_activate(scheduler.running);
    context_enter(scheduler.running->stack_pointer);
}
