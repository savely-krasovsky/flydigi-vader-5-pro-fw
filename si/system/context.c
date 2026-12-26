#include "system/context.h"
#include "system/scheduler_port.h"
#include "system/tick.h"

/* The BR23 port exports an eight-bit CLZ count to the page allocator. */
uint8_t leading_zeros(unsigned value)
{
    return __builtin_pi32v2_clz(value);
}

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
