/* The program of the SI: code and tables run from flash, and reset copies
 * the RAM image that follows them. */
ENTRY(si_reset)

/* Both BR23 ROM maps supply these entry points. */
rom_copy = memcpy;
rom_sfc_suspend = sfc_suspend;
rom_sfc_resume = sfc_resume;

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

SECTIONS
{
    INCLUDE linker/ramcode.ld
    INCLUDE linker/data.ld
    INCLUDE linker/ram.ld

    .text __flash_start : AT(__flash_start) {
        KEEP(*(.text.si_reset))
        *(.text .text.* .crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code .uECC_code)
        *(.gpio_ram .spi_code)
    }
    .registries ALIGN(4) : {
        INCLUDE linker/devices.ld
        INCLUDE linker/stores.ld
        INCLUDE linker/event_hooks.ld
        INCLUDE linker/file_systems.ld
        INCLUDE linker/tws_channels.ld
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
    INCLUDE linker/init.ld
    .rodata ALIGN(4) : {
        *(.rodata .rodata.* .bt_stack_const .ble_att_const .crypto_const)
        *(.classic_lmp_auth_const .classic_lmp_const .uECC_const)
    }
    __flash_end = ALIGN(4);
}
__ram_load = __flash_end;

/* An incompatible registration macro can leave a whole table empty even
 * though the individual drivers compiled and linked successfully. */
ASSERT(system_services_end > system_services, "Missing early initcalls")
ASSERT(storage_services_end > storage_services, "Missing platform initcalls")
ASSERT(clock_clients_end > clock_clients, "Missing clock change callbacks")

/* The development image takes the place of cfg_tool.bin, which can move to
 * the end of the first write-protected range. */
PROVIDE(__relocate_cfg = 0);
ASSERT(__external_load <= (__relocate_cfg ? 0x1e36000 - 0x370 : __cfg_start),
       "The program does not fit before cfg_tool.bin")

/* Reset copies and clears whole words. */
ASSERT((__ram_size & 3) == 0 && (__bss_size & 3) == 0, "Unaligned BR23 reset range")
