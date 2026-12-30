/* PI32v2 moves to SSP on the first interrupt. Save the complete preempted
 * context on its own stack before calling C on the interrupt stack. The
 * frame order also defines the initial stack in pxPortInitialiseStack(). */
    .section .ram_code.os.context_irq,"ax",@progbits
    .globl context_irq
    .type context_irq,@function
context_irq:
    cli
    sp = usp
    [--sp] = {r15-r0}
    [--sp] = {psr, rets, reti}
    /* Publish the saved USP before we release the outgoing stack. */
    r0 = CurrentTCB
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
    /* The word after RTI is outside the saved-context path. */
    rts

/* Both interrupt mask routines end in RTS followed by a self-branch.
 * Keep the guards outside the C symbols and next to their returns. */
    .section .ram_code.os.lock.guard,"ax",@progbits
.Llock_guard:
    goto .Llock_guard
    .section .ram_code.os.unlock.guard,"ax",@progbits
.Lunlock_guard:
    goto .Lunlock_guard

/* An exception can interrupt either stack. Save all processor state
 * before calling the board's reset handler. Never return into the fault. */
    .section .ram_code.fault,"ax",@progbits
    .globl exception_irq_handler
    .type exception_irq_handler,@function
exception_irq_handler:
    [--sp] = {ssp, usp, icfg, psr, rets, retx, rete, reti}
    [--sp] = {r15-r0}
    r0 = sp
    call fault_reset
.Lreset_wait:
    goto .Lreset_wait
    .size exception_irq_handler, .-exception_irq_handler
