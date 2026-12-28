/* Common boot contract for fixed and independent BR23 images.
 * Each profile supplies __ram_load and kernel_alignment. */
ENTRY(si_reset)
EXTERN(spi_ports spi_mux spi_routes crc8_table sbox rcon)
EXTERN(sniff_window bluetooth_settings)

/* BR23 loader contract. This board has no external RAM image. */
__ram_start = __ram_code_start;
__external_load = __ram_load + __ram_size;
__external_start = 0x800000;
__external_size = 0;

__bss_start = ABSOLUTE(ADDR(.bss.feedback));
__bss_size = ADDR(.bss.control_dma) - __bss_start;
__extra_bss_start = __heap_high_start;
__extra_bss_size = 0;

/* BR23 ROM startup uses a 1 KiB system stack and a 1 KiB user stack. */
__rom_stacks = 0x10820;
__rom_ssp = __rom_stacks + 1024;
__rom_usp = __rom_ssp + 1024;
__rom_bss = 0x11340;
__rom_spi_port = 0x2bede;
__rom_boot_args = 0x2bee0;
__rom_boot_entry = 0x111f94;

SECTIONS
{
    /* The SDK LTO stage resolves the imports of the component adapters in
     * their original order. The firmware calls the library directly. Drop
     * only the out-of-line test entries. An unexpected call is a link error. */
    /DISCARD/ : {
        *.lto.o(.text.ssp_confirm .text.ssp_compare .text.ssp_check .text.ssp_link_key)
        *.lto.o(.text.classic_encryption_key .text.classic_authenticate
                .text.classic_initialization_key .text.classic_combination_key)
    }

    . = 0x40;
    INCLUDE reconstruction/ramcode.ld

    /* A return from interrupt_unlock survives in the boot task's
     * unwritten peer record. The empty-store test compares every byte. */
    .kernel : AT(__ram_load + ADDR(.kernel)) {
        *(.ram_code.os.unlock)
        KEEP(*(.ram_code.os.unlock.guard))
        *(.text.mmu_map .text.mmu_unmap)
        *(.text.context_irq)
        *(.text.mmu_trim .text.mmu_move)
        *(.text.mmu_extend)
        *(.text.stack_switch)
        /* The fixed image starts the next pair on a word boundary.
         * The independent image packs it on a halfword boundary. */
        . = ALIGN(kernel_alignment);
        *(.text.scheduler_suspend .text.find_in_list)
    }
    /* A command can reuse a word left by queue_receive in the controller
     * task frame. Its saved PC is part of the observable request. */
    .scheduler ALIGN(4) : AT(__ram_load + ADDR(.scheduler)) {
        *(.ram_code.os.core)
        *(.ram_code.os.idle)
        *(.text.idle_advance)
        *(.text.mailbox_init)
        *(.text.scheduler_start)
        *(.text.task_cancel)
    }

    INCLUDE reconstruction/data.ld
    INCLUDE reconstruction/ram.ld
}

/* Reset copies and clears whole words. */
ASSERT((__ram_size & 3) == 0 && (__bss_size & 3) == 0, "Unaligned BR23 reset range")
