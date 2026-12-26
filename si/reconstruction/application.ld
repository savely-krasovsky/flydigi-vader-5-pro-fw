/* Independent offline link. The image uses the BR23 loader addresses
 * and resolves every application service, including Bluetooth, here. */
INCLUDE reconstruction/rom.ld
INCLUDE reconstruction/reset.ld
ENTRY(si_reset)
EXTERN(spi_ports spi_mux spi_routes usb_device_dispatch)
SECTIONS
{
    INCLUDE reconstruction/ram.ld
    . = 0x40;
    INCLUDE reconstruction/ramcode.ld
    .kernel : AT(__ram_load + ADDR(.kernel)) {
        *(.text.mmu_map .text.mmu_unmap .text.mmu_trim .text.mmu_move .text.mmu_extend)
        *(.text.context_irq .text.stack_switch .text.stack_base .text.interrupt_masked)
        *(.text.scheduler_yield)
        /* scheduler_switched runs from flash. The radio receive queue
         * also shares a name prefix with the kernel queue functions. */
        *.lto.o(.text.scheduler_suspend .text.scheduler_select .text.scheduler_resume)
        *.lto.o(.text.scheduler_wait .text.scheduler_start .text.task_*)
        *.lto.o(.text.delay_current .text.find_in_list)
        *.lto.o(.text.list_insert)
        *.lto.o(.text.enqueue .text.dequeue .text.queue_empty .text.queue_count)
        *.lto.o(.text.queue_receive_irq .text.queue_send .text.queue_destroy)
        *.lto.o(.text.mutex_*)
        */system/semaphore.o(.text.*)
        *.lto.o(.text.mailbox_*)
        *.lto.o(.text.idle_ticks .text.idle_state .text.idle_run .text.reclaim_tasks)
        *(.text.idle_advance)
        *(.text.mass_wait .text.mass_lock_destroy)
    }
    ASSERT(. <= 0x28de, "Kernel overlaps scheduler data")
    INCLUDE reconstruction/data.ld
    .startup __flash_start : AT(__flash_start) {
        KEEP(*(.text.si_reset))
        *libc.a:*(.text)
        *libcompiler-rt.a:*(.text)
    }
    .usb_controller : AT(ADDR(.usb_controller)) { *.lto.o(.text) }
    .gpio : AT(ADDR(.gpio)) { *(.gpio_ram) }
    /* Listener IDs are CRCs over the registration record. Its callback
     * and registering task name are part of that record on this board. */
    INCLUDE catalog.ld
    .application 0x1e01c54 : AT(ADDR(.application)) {
        *(.text.usb_device_dispatch)
        *(.text.mass_wake .text.mass_shutdown)
        */base/*.o(.text .text.*)
        */driver/*.o(.text .text.*)
        /* Keep the LTO board drivers with the other device initializers. */
        *.lto.o(.text.board_* .text.buttons_* .text.charger_* .text.pll_*)
        *.lto.o(.spi_code)
        *(.text.spi_open)
        */feedback/*.o(.text .text.*)
        */input/*.o(.text .text.*)
        *.lto.o(.text.input.stick .text.sample_*)
        */lighting/*.o(.text .text.*)
        */link/*.o(.text .text.*)
        */profile/*.o(.text .text.*)
        */storage/*.o(.text .text.*)
        *.lto.o(.text.file_* .text.sd.path .text.sd_*)
        */switch/*.o(.text .text.*)
        */usb/*.o(.text .text.*)
        *.lto.o(.text.dongle_*)
        *.lto.o(.text.usb_* .text.hid_* .text.mass_setup)
        /* Link the host profiles alongside the application HID handlers. */
        */bluetooth/host*.o(.text .text.*)
        */bluetooth/hid_*.o(.text .text.*)
        */bluetooth/att*.o(.text .text.*)
        */bluetooth/gatt.o(.text .text.*)
        */bluetooth/sdp.o(.text .text.*)
        INCLUDE reconstruction/stores.ld
        INCLUDE reconstruction/file_systems.ld
        INCLUDE reconstruction/spi.ld
        *(.rodata.clock_clients)
        *(.rodata .rodata.*)
    }
    ASSERT(usb_device_dispatch == 0x1e01c54 && core_name == 0x1e1488f,
           "Listener CRC uses the USB callback and the application task name")
    .radio report_catalog_end : AT(ADDR(.radio)) {
        */bluetooth/*.o(.text .text.*)
        *.lto.o(.text.idle_start .text.idle_stop .text.idle_timeout)
        *.lto.o(.text.link_task_code .text.activity_*)
        *.lto.o(.text.detach_activity .text.schedule_next)
        *.lto.o(.text.radio_* .text.classic_* .text.slot_* .text.lmp_* .text.ssp_*)
        *.lto.o(.text.discovery_* .text.search_* .text.listen_for_* .text.pause_* .text.send_page)
        *.lto.o(.text.transmit_* .text.receive_* .text.queue_received)
        *(.crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code .uECC_code)
    }
    .system 0x1e2b18c : AT(ADDR(.system)) {
        *(.text.application_event)
        *(.text .text.* .system.printf.text)
    }
    .tws_calls : { tws_calls_begin = .; *(.tws_calls) tws_calls_end = .; }
    .rodata : AT(ADDR(.rodata)) {
        *(.rodata .rodata.* .crypto_const .classic_lmp_auth_const .classic_lmp_const .uECC_const)
    }
    ASSERT(. <= __flash_end, "Code overlaps RAM image")
}
