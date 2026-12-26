/* The flash controller cannot fetch code while its clock and pins are
 * changing. Include all local helpers as well as the public entry points. */
.ram_code : AT(__ram_load + ADDR(.ram_code)) {
    /* The device open callback runs in flash, outside the bus transaction. */
    */driver/nor.o(.text.flash_address .text.flash_offset .text.nor_* .text.power_command)
    */driver/nor_bus.o(.text .text.*)
    */driver/nor_program.o(.text .text.*)
    *(.ram_code.nor)
    */driver/nor_spi.o(.text .text.* .rodata .rodata.*)
    */driver/flash_cache.o(.text .text.*)
    *(.text.sfc_set_rate .text.sfc_stop)
    */driver/sfc.o(.text .text.*)
    *(.text.standby_delay)
    */driver/standby.o(.text .text.*)
    *(.ram_code.p33)
    *(.text.shutdown_power_off)
    *(.text.power_cancel_sleep)
    *(.text.fault_entry .text.rom_restart)
    *(.text.adc_timer_irq)
    *(.text.radio_clock_offset .text.radio_bit_offset)
    *(.text.interrupt_lock .text.interrupt_unlock)
    *(.ram_code.os.*)
}
