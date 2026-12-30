/* The board supplies __flash_start and __flash_limit. The code and tables
 * run from flash and reset copies the RAM image that follows them. */
ENTRY(si_reset)

/* Both BR23 ROM maps supply these entry points. */
rom_copy = memcpy;
rom_sfc_suspend = sfc_suspend;
rom_sfc_resume = sfc_resume;
ISR_BASE = _IRQ_MEM_ADDR;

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
        *(.gpio_ram .spi_code .bt_rf_code .mem_code)
        *(.system.cpu.text .system.init.text .system.cbuf.text .system.ascii.text .system.device.text)
        *(.system.cfg_tool.text)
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
ASSERT(early_initcall_end > early_initcall_begin, "Missing early initcalls")
ASSERT(platform_initcall_end > platform_initcall_begin, "Missing platform initcalls")
ASSERT(clock_clients_end > clock_clients, "Missing clock change callbacks")

ASSERT(__external_load <= __flash_limit, "The program exceeds the board's flash area")

/* Reset copies and clears whole words. */
ASSERT((__ram_size & 3) == 0 && (__bss_size & 3) == 0, "Unaligned BR23 reset range")
