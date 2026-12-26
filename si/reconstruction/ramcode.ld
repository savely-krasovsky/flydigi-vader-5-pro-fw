/* The flash controller cannot fetch code while its clock and pins are
 * changing. Include all local helpers as well as the public entry points. */
.ram_code : AT(__ram_load + ADDR(.ram_code)) {
    */driver/nor.o(.text .text.*)
    */driver/nor_bus.o(.text .text.*)
    */driver/nor_transfer.o(.text .text.*)
    */driver/nor_spi.o(.text .text.* .rodata .rodata.*)
    */driver/flash_cache.o(.text .text.*)
    *(.text.sfc_set_rate .text.sfc_stop)
    */driver/sfc.o(.text .text.*)
    *(.text.standby_delay)
    */driver/standby.o(.text .text.*)
    *(.ram_code.p33)
    */driver/p33_timer.o(.text .text.*)
    *(.text.shutdown_power_off)
    *(.text.power_cancel_sleep)
    *(.text.fault_entry .text.rom_restart)
    *(.text.adc_timer_irq)
    *(.text.radio_clock_offset .text.radio_bit_offset)
    *(.text.interrupt_lock .text.interrupt_unlock)
}
