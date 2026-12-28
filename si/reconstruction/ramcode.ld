/* Set the flash offset once. The RAM code and initialized data that
 * follow this guard share the same load offset until the IRQ stack. */
.data_magic __ram_code_start : AT(__ram_load) { *(.data_magic) }

/* The flash controller cannot fetch code while its clock and pins are
 * changing. Include all local helpers as well as the public entry points. */
.ram_code : {
    /* The vendor search timeout reads the peer field after clearing the
     * request. Its HCI event therefore includes six bytes at RAM + 92,
     * inside p33_and. Keep the PMU bus first in the boot copy. */
    *(.ram_code.p33)
    *(.text.sfc_set_rate .text.sfc_stop)
    *(.text.standby_delay)
    */driver/sfc.o(.text .text.*)
    *(.text.shutdown_power_off)
    *(.text.adc_timer_irq)
    *(.ram_code.nor)
    */driver/flash_cache.o(.text .text.*)
    */driver/standby.o(.text .text.*)
    *(.ram_code.power)
    *(.text.radio_clock_offset .text.radio_bit_offset)
    *(.text.rom_restart)
    *(.text.fault_entry)
    *(.ram_code.os.lock)
    KEEP(*(.ram_code.os.lock.guard))
}
