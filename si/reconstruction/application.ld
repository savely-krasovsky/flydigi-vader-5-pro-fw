/* Independent offline link. The image uses the BR23 loader addresses
 * and resolves every application service, including Bluetooth, here. */
INCLUDE reconstruction/rom.ld
ENTRY(si_reset)
EXTERN(spi_ports spi_mux spi_routes crc8_table sbox rcon usb_device_dispatch)
EXTERN(sniff_window bluetooth_settings core_name)
SECTIONS
{
    INCLUDE reconstruction/probes.ld
    INCLUDE reconstruction/ram.ld
    . = 0x40;
    INCLUDE reconstruction/ramcode.ld
    /* A return from interrupt_unlock survives in the boot task's
     * unwritten peer record. The empty-store test compares every byte. */
    .kernel 0xd70 : AT(__ram_load + ADDR(.kernel)) {
        *(.ram_code.os.unlock)
        KEEP(*(.ram_code.os.unlock.guard))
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
    /* Reset copies the entire prefix, including the zero-filled bytes
     * between the allocator and the clock limits. Keep private C state
     * here, clear of the fixed RAM structures and DMA buffers. */
    . = ADDR(.data.allocator) + SIZEOF(.data.allocator);
    .data.private : AT(__ram_load + ADDR(.data.private)) {
        *(.data .data.*)
    }
    .bss.private (NOLOAD) : AT(__ram_load + ADDR(.bss.private)) {
        *(.bss .bss.* COMMON)
    }
    private_end = ALIGN(4);
    ASSERT(. <= ADDR(.data.clock_limits), "Private data overlaps clock limits")

    .startup __flash_start : AT(__flash_start) {
        KEEP(*(.text.si_reset))
        *libc.a:*(.text)
        *libcompiler-rt.a:*(.text)
    }
    .usb_controller : AT(ADDR(.usb_controller)) { *.lto.o(.text) }
    .gpio : AT(ADDR(.gpio)) { *(.gpio_ram) }
    /* The storage task and its helpers share the space between the USB
     * controller and the event listener. Keep the listener group intact. */
    .usb_storage : AT(ADDR(.usb_storage)) {
        *(.text.mass_*)
        /* Poll the USB and OTG idle targets beside the storage worker. */
        *(.text.sleep_timeout)
    }
    ASSERT(. <= 0x1e01c16, "USB storage overlaps the application")
    /* Listener IDs are CRCs over the registration record. Its callback
     * and registering task name are part of that record on this board. */
    INCLUDE catalog.ld
    /* A missing peer record leaves saved addresses in the controller
     * task's buffer. They are copied verbatim, including the VM reader,
     * its descriptor, and return PCs in RTC, interrupt and queue code.
     * After the first boot the saved RF trim skips a measurement. The
     * stack then contains a file mode pointer and a PC from sd_open. */
    .descriptors catalog_end : AT(ADDR(.descriptors)) {
        *(.rodata.sdp_services)
        *.lto.o(.rodata.address_reply)
        *(.rodata.otg_port .rodata.idle_app_name .rodata.charger_name)
        */bluetooth/commands.o(.rodata.*)
        /* The empty command format shares the terminator of "(null)". */
        */system/diagnostic.o(.rodata.str1.1)
        */bluetooth/lmp*.o(.rodata.*_fields)
    }
    /* The linker shares the file mode "r" with the suffix of "edr". */
    .names 0x1e16456 : AT(ADDR(.names)) {
        */bluetooth/classic_sleep.o(.rodata.str1.1)
        */storage/address.o(.rodata.str1.1)
        names_end = .;
    }
    /* application_event is the other callback covered by a listener CRC. */
    .services 0x1e2b18c : AT(ADDR(.services)) {
        *(.text.application_event)
        */system/application.o(.text .text.*)
        */system/app_start.o(.text .text.*)
        */storage/file_open.o(.text .text.*)
        */storage/file_io.o(.text.file_attributes)
        *.lto.o(.text.file_close .text.file_flash_offset)
        */storage/file_io.o(.text .text.*)
        *.lto.o(.text.sd_mount)
        *.lto.o(.text.sd.path)
        services_end = .;
    }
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
        /* Place the task definitions beside the application entry points. */
        *(.rodata.task_configs)
        */usb/mass.o(.rodata.mass_interface)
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
        *.lto.o(.text.profile.step)
        */profile/step.o(.text.profile.step)
        */profile/*.o(EXCLUDE_FILE (*/profile/mapping.o) .text .text.*)
        *.lto.o(.text.mapping_index .text.mapping_press .text.track_*)
        */switch/*.o(.text .text.*)
        *.lto.o(.text.switch.reports .text.switch_end_write)
        */storage/*.o(.text .text.*)
        *.lto.o(.text.file_* .text.sd_*)
        */input/reports.o(.rodata.xinput_buttons)
        board_end = .;
    }
    /* The fixed-length link has room for the allocator after the
     * tables. The expandable image reserves that area for larger groups. */
    .stack_allocator stack_allocator_start : AT(ADDR(.stack_allocator)) {
        */system/stack.o(.text.stack_allocate)
        stack_allocator_end = .;
    }
    /* The VM reader and its callers leave return addresses in a peer
     * record. Move the update client and timer services together if a
     * larger board module reaches that fixed boundary. */
    .board_services board_services_start : AT(ADDR(.board_services)) {
        *.lto.o(.text.update.client)
        */system/timer_clock.o(.text .text.*)
        */system/tick.o(.text .text.*)
        */system/sleep.o(.text .text.*)
        */system/stack.o(.text .text.*)
        board_services_end = ALIGN(4);
    }
    ASSERT(board_limit <= ADDR(.vm) &&
           (board_services_start == flash_tail || board_services_end <= ADDR(.vm) ||
            (board_services_start == radio_tables_end && board_services_end <= ADDR(.services))),
           "Device and input code overlaps record access")
    .profiles vm_end : AT(ADDR(.profiles)) {
        */profile/mapping.o(.text .text.*)
        *.lto.o(.text.switch_subcommand)
        */usb/*.o(.text .text.*)
        *.lto.o(.text.dongle_*)
        *.lto.o(.text.usb_* .text.hid_*)
        /* The inbound ACL frame spans the Classic and LE profiles.
         * Group its dispatcher with the host and keep the separate ATT
         * response builders alongside the controller transport. */
        */bluetooth/host*.o(.text .text.*)
        *.lto.o(.text.host_acl)
        */bluetooth/att.o(.text .text.*)
        */bluetooth/transport.o(.text .text.*)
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
    /* Keep the channel registry in flash. Plain constants can share
     * the RAM copy with private data in the offline development image. */
    .channels : AT(ADDR(.channels)) {
        INCLUDE reconstruction/tws_channels.ld
        channels_end = .;
    }
    .radio names_end : AT(ADDR(.radio)) {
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
        radio_end = .;
    }
    /* Keep the independent LTO library intact when radio code grows
     * into the space before the fixed application event callback. */
    .micro_ecc ecc_start : AT(ADDR(.micro_ecc)) {
        *.lto.o(.text.vli_* .text.EccPoint_* .text.XYcZ_* .text.muladd .text.apply_z)
        ecc_end = .;
    }
    .controller_library controller_library_start : AT(ADDR(.controller_library)) {
        *(.crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code)
    }
    .apps : AT(ADDR(.apps)) {
        */system/apps.o(.text .text.*)
    }
    .radio_tables : AT(ADDR(.radio_tables)) {
        *.lto.o(.rodata.basic_* .rodata.enhanced_* .rodata.refresh_encryption)
        radio_tables_end = ALIGN(4);
    }
    ASSERT(. <= ADDR(.services), "Radio and app handlers overlap services")
    .constants constants_start : AT(constants_load) {
        /* Keep the fractional PLL table and charger operations with the
         * device constants, leaving room for the host and Switch profiles. */
        *(.rodata EXCLUDE_FILE (*/bluetooth/radio_pll.o */driver/devices.o) .rodata.*)
    }
    ASSERT(channels_end <= ADDR(.catalog) &&
           (constants_start == private_end || constants_start + SIZEOF(.constants) <= ADDR(.catalog)),
           "Profiles or constants overlap the catalog")
    ASSERT(constants_start >= __flash_start || constants_start + SIZEOF(.constants) <= ADDR(.data.clock_limits),
           "Private data and tables overlap clock limits")
    .tasks services_end : AT(ADDR(.tasks)) {
        */system/*.o(.text .text.*)
        *.lto.o(.text.system.timer .text.heap.* .text.event_*)
        /* The integer PLL table fits before the storage backends. Leave
         * enough space at the flash tail for the complete curve library. */
        */bluetooth/radio_pll.o(.rodata.pll_integer)
    }
    ASSERT(usb_device_dispatch == 0x1e01c54 && core_name == 0x1e1488f,
           "Listener CRC uses the USB callback and the application task name")
    ASSERT(. <= ADDR(.backends), "System services overlap record backends")
    .system stores_end : AT(ADDR(.system)) {
        *(.text .text.*)
    }
    .tws_calls : { tws_calls_begin = .; *(.tws_calls) tws_calls_end = .; }
    .rodata : AT(ADDR(.rodata)) {
        */driver/devices.o(.rodata.charger_ops)
        *(.rodata .rodata.* .crypto_const .classic_lmp_auth_const .classic_lmp_const)
        flash_tail = ALIGN(4);
    }
}

/* Evaluate the load addresses after all section sizes are known. The
 * development model lets the RAM copy follow expanded code and reserves
 * cfg_tool.bin before the end of the first protected range. */
INCLUDE reconstruction/reset.ld
PROVIDE(__relocate_cfg = 0);
ASSERT(__relocate_cfg == 0 || __relocate_cfg == 1, "Invalid cfg_tool.bin relocation mode")
stack_allocator_start = __relocate_cfg ? board_end : flash_tail;
board_limit = __relocate_cfg ? stack_allocator_end : board_end;
move_board_services = __relocate_cfg && board_limit + SIZEOF(.board_services) > ADDR(.vm);
move_ecc = __relocate_cfg && radio_end + SIZEOF(.micro_ecc) + SIZEOF(.controller_library)
           + SIZEOF(.apps) + SIZEOF(.radio_tables) > ADDR(.services);
/* Only one group fits at the end of flash. If both grow, board services
 * follow the radio tables in the space vacated by the curve library. */
board_services_start = move_board_services ? (move_ecc ? radio_tables_end : flash_tail) : board_limit;
move_constants = __relocate_cfg && channels_end + SIZEOF(.constants) > ADDR(.catalog);
constants_start = move_constants ? private_end : channels_end;
ecc_start = move_ecc ? flash_tail : radio_end;
controller_library_start = move_ecc ? radio_end : ecc_end;
code_end = __relocate_cfg ? flash_tail : stack_allocator_end;
__ram_load = MAX(__ram_load, ALIGN(MAX(code_end, MAX(board_services_end, ecc_end)), 4));
__flash_end = __ram_load;
__external_load = __ram_load + __ram_size;
constants_load = constants_start < __ram_size ? __ram_load + constants_start : constants_start;
ASSERT(__relocate_cfg || __external_load <= 0x1e3541c, "Application overlaps cfg_tool.bin")
ASSERT(__external_load + 0x370 <= 0x1e36000, "Application and cfg_tool.bin exceed protected area")
