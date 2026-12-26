/* PI32v2 moves to SSP on the first interrupt. Save the complete preempted
 * context on its own stack before calling C on the interrupt stack. The
 * frame order also defines the initial stack in stack_prepare(). */
    .section .text.context_irq,"ax",@progbits
    .globl context_irq
    .type context_irq,@function
context_irq:
    cli
    sp = usp
    [--sp] = {r15-r0}
    [--sp] = {psr, rets, reti}
    r0 = sp
    sp = __irq_stack_top
    call context_exchange
    sp = r0
    {psr, rets, reti} = [sp++]
    {r15-r0} = [sp++]
    usp = sp
    sp = ssp
    sti
    rti
    .size context_irq, .-context_irq

/* First task. There is no interrupted user stack on this path. */
    .section .text.context_enter,"ax",@progbits
    .globl context_enter
    .type context_enter,@function
context_enter:
    sp = r0
    {psr, rets, reti} = [sp++]
    {r15-r0} = [sp++]
    sti
    rti
    .size context_enter, .-context_enter
