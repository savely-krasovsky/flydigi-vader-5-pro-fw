/* The flash controller cannot fetch code while its clock and pins are
 * changing. Include all local helpers as well as the public entry points. */
.ram_code : AT(__ram_load + ADDR(.ram_code)) {
    /* The vendor search timeout reads the peer field after clearing the
     * request. Its HCI event therefore includes six bytes at RAM + 92,
     * inside p33_and. Keep the PMU bus first in the boot copy. */
    *(.ram_code.p33)
    *(.ram_code.nor)
    */driver/flash_cache.o(.text .text.*)
    *(.text.sfc_set_rate .text.sfc_stop)
    */driver/sfc.o(.text .text.*)
    *(.text.standby_delay)
    */driver/standby.o(.text .text.*)
    *(.text.shutdown_power_off)
    *(.ram_code.power)
    *(.text.fault_entry .text.rom_restart)
    *(.text.adc_timer_irq)
    *(.text.radio_clock_offset .text.radio_bit_offset)
    *(.ram_code.os.lock .ram_code.os.unlock)
    *(.ram_code.os.*)
}
