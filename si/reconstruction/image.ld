/* The program of the SI: code and tables run from flash, and reset copies
 * the RAM image that follows them. */
INCLUDE reconstruction/rom.ld
ENTRY(si_reset)

/* The loader starts the program behind its header in the application area.
 * cfg_tool.bin follows the program in the file system of 3.6.0.5. */
__flash_start = 0x1e000c0;
__cfg_start = 0x1e3541c;
__ram_code_start = 0;

/* The BR23 loader contract. This board has no external RAM image. */
__ram_start = __ram_code_start;
__external_load = __ram_load + __ram_size;
__external_start = 0x800000;
__external_size = 0;

__bss_start = ABSOLUTE(ADDR(.bss.feedback));
__bss_size = ADDR(.bss.usb_dma) - __bss_start;

SECTIONS
{
    INCLUDE reconstruction/ramcode.ld
    INCLUDE reconstruction/data.ld
    INCLUDE reconstruction/ram.ld

    /* The state of the modules takes the place of the struct in which 3.6.0.5
     * keeps most of it, so that the radio buffers and the heap stay where
     * they are there. It comes last here: every other section has taken its
     * variables by then. */
    .bss.modules 0x7310 (NOLOAD) : { *(.bss .bss.* COMMON) . = ALIGN(4); }
    ASSERT(. <= ADDR(.bss.classic_exchange), "The state of the modules overlaps the radio buffers")

    .text __flash_start : AT(__flash_start) {
        KEEP(*(.text.si_reset))
        *(.text .text.* .crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code .uECC_code)
        *(.gpio_ram .spi_code)
    }
    .registries ALIGN(4) : {
        INCLUDE reconstruction/devices.ld
        INCLUDE reconstruction/stores.ld
        INCLUDE reconstruction/event_hooks.ld
        INCLUDE reconstruction/file_systems.ld
        INCLUDE reconstruction/tws_channels.ld
        targets = .;
        KEEP(*(.lp_target))
        idle_targets_end = .;
        clock_clients = .;
        KEEP(*(.clock_critical_txt))
        clock_clients_end = .;
        tws_calls_begin = .;
        KEEP(*(.tws_sync_call))
        tws_calls_end = .;
    }
    INCLUDE reconstruction/init.ld
    .rodata ALIGN(4) : {
        *(.rodata .rodata.* .bt_stack_const .ble_att_const .crypto_const)
        *(.classic_lmp_auth_const .classic_lmp_const .uECC_const)
    }
    __flash_end = ALIGN(4);
}
__ram_load = __flash_end;

/* The development image takes the place of cfg_tool.bin, which can move to
 * the end of the first write-protected range. */
PROVIDE(__relocate_cfg = 0);
ASSERT(__external_load <= (__relocate_cfg ? 0x1e36000 - 0x370 : __cfg_start),
       "The program does not fit before cfg_tool.bin")

/* Reset copies and clears whole words. */
ASSERT((__ram_size & 3) == 0 && (__bss_size & 3) == 0, "Unaligned BR23 reset range")
