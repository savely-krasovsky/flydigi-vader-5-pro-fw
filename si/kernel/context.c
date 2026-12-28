#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"

/* The BR23 port exports an eight-bit CLZ count to the page allocator. */
uint8_t leading_zeros(unsigned value)
{
    return __builtin_pi32v2_clz(value);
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
