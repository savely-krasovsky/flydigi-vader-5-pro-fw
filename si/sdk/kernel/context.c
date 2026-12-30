#include "kernel/context.h"
#include "kernel/interrupt.h"
#include "kernel/tick.h"

uint32_t ucPortCountLeadingZeros(uint32_t value)
{
    return __builtin_pi32v2_clz(value);
}

_Noreturn void context_start(void)
{
    tick_start();
    request_irq(IRQ_SOFT0_IDX, 0, context_irq, 0);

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

    /* RTI does not come here. The registers are for a debugger. */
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
