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

/* Return to the BR23 mask ROM. This runs from RAM because flash access
 * is suspended before the ROM's stacks, workspace and boot arguments are
 * initialized. RTI replaces the complete execution context. */
#define ROM_STACK_BYTES 2048
#define ROM_BSS_BYTES 228
#define ROM_OSCILLATOR_HZ 24000000
#define ROM_SPI_PORT 12

    .section .text.rom_restart,"ax",@progbits
    .globl rom_restart
    .type rom_restart,@function
rom_restart:
    ssp = __rom_ssp
    sp = ssp
    usp = __rom_usp
    call mmu_disable
    call sfc_prepare_rom

    r0 = 0
    r1 = __rom_stacks
    r2 = ROM_STACK_BYTES
    r2 = r2 >> 2
.Lrom_stacks:
    rep r2 {
        [r1++=4] = r0
    }
    if (r2 != 0) goto .Lrom_stacks

    r0 = 0
    r1 = __rom_bss
    r2 = ROM_BSS_BYTES
    r2 = r2 >> 2
.Lrom_bss:
    rep r2 {
        [r1++=4] = r0
    }
    if (r2 != 0) goto .Lrom_bss

    r1 = ROM_OSCILLATOR_HZ
    r0 = __rom_boot_args
    [r0] = r1
    r1 = ROM_SPI_PORT
    r0 = __rom_spi_port
    b[r0] = r1

    r1_r0 = 0
    r3_r2 = 0
    r5_r4 = 0
    r7_r6 = 0
    r9_r8 = 0
    r11_r10 = 0
    r13_r12 = 0
    r15_r14 = 0
    psr = r0
    rete = r0
    retx = r0
    rets = r0
    reti = r0
    reti = __rom_boot_entry
    rti
    .size rom_restart, .-rom_restart
