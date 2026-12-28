/* Offline component link. Keep reconstructed code separate from the
 * addresses of all imported services. No loader or reset vector here. */
INCLUDE reconstruction/rom.ld
INCLUDE reconstruction/imports.ld
ENTRY(command_receive)
__ram_load = 0;
EXTERN(spi_ports spi_mux spi_routes crc8_table sbox rcon)
EXTERN(sniff_window bluetooth_settings)
SECTIONS
{
    /* The scheduler is linked separately in this profile. */
    . = 0x28de;
    INCLUDE reconstruction/data.ld
    INCLUDE reconstruction/ramcode.ld
    .scheduler : { *(.ram_code.os.*) }
    INCLUDE reconstruction/ram.ld
    INCLUDE reconstruction/catalog.ld
    .text 0x1e40000 : {
        *.lto.o(.spi_code)
        *.lto.o(.text.profile.step)
        */profile/step.o(.text.profile.step)
        *(.text .text.* .gpio_ram .crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code .uECC_code)
    }
    .tws_calls : { tws_calls_begin = .; KEEP(*(.tws_sync_call)) tws_calls_end = .; }
    .rodata : {
        INCLUDE reconstruction/devices.ld
        INCLUDE reconstruction/stores.ld
        INCLUDE reconstruction/event_hooks.ld
        targets = .;
        KEEP(*(.lp_target))
        idle_targets_end = .;
        INCLUDE reconstruction/file_systems.ld
        INCLUDE reconstruction/spi.ld
    }
    INCLUDE reconstruction/init.ld
    .constants : {
        INCLUDE reconstruction/tws_channels.ld
        *(.bt_stack_const .rodata .rodata.* .ble_att_const .crypto_const .classic_lmp_auth_const .classic_lmp_const .uECC_const)
    }
}
ASSERT(SIZEOF(.hi_timer) == 0, "Unexpected high-priority timers")
