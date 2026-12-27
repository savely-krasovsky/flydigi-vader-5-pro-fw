/* Independent offline link. The image uses the BR23 loader addresses
 * and resolves every application service, including Bluetooth, here. */
INCLUDE reconstruction/rom.ld
INCLUDE reconstruction/reset.ld
ENTRY(si_reset)
EXTERN(spi_ports spi_mux spi_routes crc8_table sbox rcon usb_device_dispatch)
EXTERN(sniff_window bluetooth_settings core_name)
SECTIONS
{
    INCLUDE reconstruction/ram.ld
    . = 0x40;
    INCLUDE reconstruction/ramcode.ld
    /* A return from interrupt_unlock survives in the boot task's
     * unwritten peer record. The empty-store test compares every byte. */
    .kernel 0xd70 : AT(__ram_load + ADDR(.kernel)) {
        *(.ram_code.os.unlock)
        *(.text.mmu_map .text.mmu_unmap)
        *(.text.context_irq)
        *(.text.mmu_trim .text.mmu_move)
        *(.text.mmu_extend)
        *(.text.stack_switch)
        *(.text.scheduler_suspend .text.find_in_list)
    }
    /* A command can reuse a word left by queue_receive in the controller
     * task frame. Its saved PC is part of the observable request. */
    .scheduler 0x1254 : AT(__ram_load + ADDR(.scheduler)) {
        *(.ram_code.os.core)
        *(.ram_code.os.idle)
        *(.text.idle_advance)
        *(.text.mailbox_init)
        *(.text.scheduler_start)
        *(.text.task_cancel)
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
    /* The storage task and its helpers share the space between the USB
     * controller and the event listener. Keep the listener group intact. */
    .usb_storage : AT(ADDR(.usb_storage)) { *(.text.mass_*) }
    ASSERT(. <= 0x1e01c16, "USB storage overlaps the application")
    /* Listener IDs are CRCs over the registration record. Its callback
     * and registering task name are part of that record on this board. */
    INCLUDE catalog.ld
    /* A missing peer record leaves saved addresses in the controller
     * task's buffer. They are copied verbatim, including the VM reader,
     * its descriptor, and return PCs in RTC, interrupt and queue code. */
    .vm 0x1e0d574 : AT(ADDR(.vm)) {
        */storage/backend.o(.text.vm_accept)
        *(.text.vm.access)
        */storage/records.o(.text .text.*)
        vm_end = .;
    }
    .backends 0x1e2cb38 : AT(ADDR(.backends)) {
        INCLUDE reconstruction/stores.ld
    }
    .application 0x1e01c16 : AT(ADDR(.application)) {
        *(.text.usb_disable)
        */base/*.o(.text .text.*)
        */driver/wakeup.o(.text .text.*)
        */driver/spi_pins.o(.text .text.*)
        */driver/clock_plan.o(.text .text.*)
        */driver/adc*.o(.text .text.*)
        */driver/board*.o(.text .text.*)
        */driver/charger*.o(.text .text.*)
        */driver/clock.o(.text.clock_*)
        */driver/power.o(.text.power.watchdog .text.watchdog_set .text.power_timeout)
    }
    .board 0x1e02b30 : AT(ADDR(.board)) {
        */driver/rtc_gpio.o(.text .text.*)
        */driver/*.o(.text .text.*)
        /* Keep the LTO board drivers with the other device initializers. */
        *.lto.o(.text.aes_encrypt_block .text.ccm_transfer)
        *.lto.o(.text.app_core)
        *.lto.o(.text.board_* .text.buttons_* .text.charger_* .text.pll_*)
        *.lto.o(.text.sleep_timer_* .text.sleep_system_irq .text.power.*)
        *.lto.o(.spi_code)
        *(.text.spi_open)
        */feedback/*.o(.text .text.*)
        */input/*.o(.text .text.*)
        *.lto.o(.text.gamepad_service)
        *.lto.o(.text.input.stick .text.sample_*)
        */lighting/*.o(.text .text.*)
        */link/*.o(.text .text.*)
        *.lto.o(.text.indicator_refresh .text.user_task)
        */profile/*.o(.text .text.*)
        *.lto.o(.text.mapping_index .text.mapping_press .text.track_* .text.profile.step)
        */switch/*.o(.text .text.*)
        *.lto.o(.text.switch.reports .text.switch_end_write)
        */storage/*.o(.text .text.*)
        *.lto.o(.text.file_* .text.sd.path .text.sd_* .text.update.client)
    }
    ASSERT(. <= ADDR(.vm), "Device and input code overlaps record access")
    .profiles vm_end : AT(ADDR(.profiles)) {
        *.lto.o(.text.switch_subcommand)
        */usb/*.o(.text .text.*)
        *.lto.o(.text.dongle_*)
        *.lto.o(.text.usb_* .text.hid_*)
        /* The inbound ACL frame spans the Classic and LE profiles.
         * Group its dispatcher with the host and keep the separate ATT
         * response builders alongside the controller transport. */
        */bluetooth/host*.o(.text .text.*)
        *.lto.o(.text.host_acl)
        */bluetooth/smp*.o(.text .text.*)
        */bluetooth/hid_*.o(.text .text.*)
        *.lto.o(.text.sdp.reply)
        INCLUDE reconstruction/devices.ld
        *(.rodata.event_hooks)
        event_hooks_end = .;
        *(.rodata.targets)
        idle_targets_end = .;
        INCLUDE reconstruction/file_systems.ld
        INCLUDE reconstruction/spi.ld
        *(.rodata.clock_clients)
        clock_clients_end = .;
    }
    INCLUDE reconstruction/init.ld
    .constants : AT(ADDR(.constants)) {
        INCLUDE reconstruction/tws_channels.ld
        /* Keep the radio PLL tables in the device constants area after
         * the system code, leaving room for the host and Switch profiles. */
        *(.rodata EXCLUDE_FILE (*/bluetooth/radio_pll.o) .rodata.*)
    }
    ASSERT(. <= ADDR(.catalog), "Application constants overlap the catalog")
    .radio catalog_end : AT(ADDR(.radio)) {
        */bluetooth/*.o(.text .text.*)
        *.lto.o(.text.idle_start .text.idle_stop .text.idle_timeout)
        *.lto.o(.text.link_task_code .text.activity_*)
        *.lto.o(.text.detach_activity .text.schedule_next .text.sniff_request)
        *.lto.o(.text.bt_rf_code .text.radio_* .text.classic_* .text.slot_* .text.lmp_* .text.ssp_* .text.tws_*)
        *.lto.o(.text.packet_* .text.le.* .text.afh_* .text.controller_* .text.thread)
        *.lto.o(.text.hci_*)
        *.lto.o(.text.le_* .text.list_connect)
        *.lto.o(.text.discovery_* .text.search_* .text.listen_for_* .text.pause_* .text.send_page)
        *.lto.o(.text.transmit_* .text.receive_* .text.queue_received)
        *.lto.o(.text.vli_* .text.EccPoint_* .text.XYcZ_* .text.muladd .text.apply_z)
        *(.crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code)
    }
    .apps : AT(ADDR(.apps)) {
        */system/apps.o(.text .text.*)
    }
    /* application_event is the other callback covered by a listener CRC. */
    .services 0x1e2b18c : AT(ADDR(.services)) {
        *(.text.application_event)
        */system/*.o(.text .text.*)
        *.lto.o(.text.system.timer .text.heap.* .text.event_*)
    }
    ASSERT(usb_device_dispatch == 0x1e01c54 && core_name == 0x1e1488f,
           "Listener CRC uses the USB callback and the application task name")
    ASSERT(. <= ADDR(.backends), "System services overlap record backends")
    .system stores_end : AT(ADDR(.system)) {
        *(.text .text.*)
    }
    .tws_calls : { tws_calls_begin = .; *(.tws_calls) tws_calls_end = .; }
    .rodata : AT(ADDR(.rodata)) {
        *(.rodata .rodata.* .crypto_const .classic_lmp_auth_const .classic_lmp_const)
    }
    ASSERT(. <= __flash_end, "Code overlaps RAM image")
}
