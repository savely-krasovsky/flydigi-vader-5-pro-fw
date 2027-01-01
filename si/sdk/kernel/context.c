#include "kernel/context.h"
#include "driver/br23.h"
#include "kernel/interrupt.h"
#include "kernel/scheduler.h"
#include "kernel/tick.h"

/* The page allocator calls this during a task switch. */
KERNEL_RAM(core) uint32_t ucPortCountLeadingZeros(uint32_t value)
{
    return __builtin_pi32v2_clz(value);
}

/* Soundbox queues use the SI port so the software interrupt waits until
 * the outermost interrupt lock has been released. */
KERNEL_RAM(core) void vPortYield(void)
{
    critical_enter();
    if (xTaskSwitchContext() && CurrentTCB[0] != highCurrentTCB[0])
        __asm__ volatile("swi 0" ::: "memory");
    local_irq_enable();
}

/* Publish the incoming task before acknowledging the software IRQ. */
KERNEL_RAM(core) void scheduler_switched(void)
{
    CurrentTCB[0] = highCurrentTCB[0];
    SOFT_CLEAR_PENDING = 1;
}

BaseType_t xPortStartScheduler(void)
{
    tick_start();
    request_irq(IRQ_SOFT0_IDX, 0, context_irq, 0);

    /* The boot stack remains active while the MMU maps the first task.
     * R4 holds the task slot across the call. Restore the 19-word frame
     * made by pxPortInitialiseStack, including the entry address in RETI. */
    __asm__ volatile("cli\n"
                     "r4 = CurrentTCB\n"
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
