/* Reset copies this code and the initialized data after it from flash. */
.data_magic __ram_code_start : AT(__ram_load) { *(.data_magic) }

.ram_code : {
    /* The flash controller cannot fetch code while its clock and pins are
     * changing. Include all local helpers as well as the public entry points. */
    *(.ram_code .ram_code.*)
    */driver/sfc.o(.text .text.*)
    */driver/standby.o(.text .text.*)
    *(.text.sfc_set_rate .text.sfc_stop .text.standby_delay)
    *(.text.shutdown_power_off .text.fault_entry)
    /* These run in every interrupt or task switch, or while flash is remapped. */
    *(.text.mmu_map .text.mmu_unmap .text.mmu_trim .text.mmu_move .text.mmu_extend)
    *(.text.context_irq .text.stack_switch .text.adc_timer_irq)
    *(.text.radio_clock_offset .text.radio_bit_offset)
    *(.text.scheduler_suspend .text.scheduler_start .text.find_in_list)
    *(.text.idle_advance .text.mailbox_init .text.task_cancel)
}
