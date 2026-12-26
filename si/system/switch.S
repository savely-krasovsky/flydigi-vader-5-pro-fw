#include "context.h"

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
    /* Publish the saved USP before we release the outgoing stack. */
    r0 = scheduler + SCHEDULER_RUNNING_OFFSET
    r1 = [r0]
    r2 = sp
    [r1] = r2
    sp = __irq_stack_top
    call stack_switch
    /* The selected task owns the incoming frame at Task.stack_pointer. */
    r1 = [r0]
    sp = r1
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

/* An exception can interrupt either stack. Save all processor state
 * before calling the board's reset handler. Never return into the fault. */
    .section .text.fault_entry,"ax",@progbits
    .globl fault_entry
    .type fault_entry,@function
fault_entry:
    [--sp] = {ssp, usp, icfg, psr, rets, retx, rete, reti}
    [--sp] = {r15-r0}
    r0 = sp
    call fault_reset
.Lreset_wait:
    goto .Lreset_wait
    .size fault_entry, .-fault_entry
