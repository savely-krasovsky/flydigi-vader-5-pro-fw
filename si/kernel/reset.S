/* PI32v2 reset runs on the loader's stack until the handoff is safe.
 * REP consumes as many words as the core supports and leaves the count
 * of remaining words in its operand. Empty regions are valid. */
    .section .text.si_reset,"ax",@progbits
    .globl si_reset
    .type si_reset,@function
si_reset:
    call boot_accept
    sp = __irq_stack_top
    ssp = __irq_stack_top

    [--sp] = {r2-r0}
    r0 = __external_load
    r1 = __external_start
    r2 = __external_size
    r2 = r2 >> 2
.Lexternal:
    rep r2 {
        r3 = [r0++=4]
        [r1++=4] = r3
    }
    if (r2 > 0) goto .Lexternal
    {r2-r0} = [sp++]

    r3 = __bss_start
    r1 = 0
    r2 = __bss_size
    r2 = r2 >> 2
.Lclear:
    rep r2 {
        [r3++=4] = r1
    }
    if (r2 != 0) goto .Lclear

    r3 = __extra_bss_start
    r1 = 0
    r2 = __extra_bss_size
    r2 = r2 >> 2
.Lextra:
    rep r2 {
        [r3++=4] = r1
    }
    if (r2 != 0) goto .Lextra

    r4 = __ram_start
    r1 = __ram_load
    r2 = __ram_size
    r2 = r2 >> 2
.Lcopy:
    rep r2 {
        r3 = [r1++=4]
        [r4++=4] = r3
    }
    if (r2 != 0) goto .Lcopy

    r2 = icfg
    r2 = r2 & 0xfffffcff
    icfg = r2
    call board_early_init
    call board_boot_check
    r0 = kernel_start
    goto r0
    .size si_reset, .-si_reset
