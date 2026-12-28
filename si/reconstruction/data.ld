/* Reset copies this entire prefix from flash, including gaps and zero
 * state. Its variables stay where 3.6.0.5 has them, so that the comparisons
 * see the same addresses and the same free heap. */
ASSERT(. <= 0x28de, "RAM code overlaps the initialized data")
.data.idle_name 0x28de : { *(.data.idle_name) }
.os_data : { *(.os_data) }
ASSERT(SIZEOF(.os_data) == 56 && running_tasks == 0x28e8 &&
       ready_mask == 0x28f4 && scheduler_ticks == 0x2904 &&
       selected_tasks == 0x2914, "Scheduler ABI")
ASSERT(idle_task == 0x2918, "Idle task slot")
__ram_code_end = ABSOLUTE(.);

.data.board_config ALIGN(16) : {
    *(.data.charger_config) *(.data.board_pins) *(.data.touch_delay) *(.data.reference_count)
    *(.data.charger_control) *(.data.wake_mask) *(.data.nor_clock)
    *(.data.active_apps) *(.data.mounts) *(.data.tws_media_queue) *(.data.idle_timer)
}
.data.runtime ALIGN(16) : {
    *(.data.startup_slot) *(.data.activity_timer) *(.data.le_signal_id)
    *(.data.version_of_main) *(.data.jiffies) *(.data.high_ticks)
    *(.data.timer_queues) *(.data.radio_activities)
    *(.data.sniff_window) *(.data.board) *(.data.firmware_revision)
    *(.data.events) *(.data.bluetooth_settings) *(.data.mapping)
}
.data.patterns : { *(.data.patterns) }
ASSERT(patterns == 0x2db9 && SIZEOF(.data.patterns) == 7040, "Lighting pattern banks")

.data.radio_config : {
    *(.data.radio_config) *(.data.controller_workers) *(.data.hci_info)
}

/* Initialized controller records alternate with zero-filled state. */
.ble_ll_data : { *(.ble_ll_data) }
ASSERT(le_suggested_tx_octets == 0x4dfc && le_suggested_tx_time == 0x4dfe,
       "LE suggested data length")
ASSERT(le_initial_tx_octets == 0x4e00 && le_initial_tx_time == 0x4e02,
       "LE initial data length")
ASSERT(SIZEOF(.ble_ll_data) == 12, "LE data length defaults")
.data.le_info : { *(.data.le_info) }
.bss.radio_scan (NOLOAD) : { *(.bss.le_current_radio) *(.bss.scan_turn) }
.bss.extra_window (NOLOAD) : { *(.bss.extra_window) }
.classic_lmp_data : { *(.classic_lmp_data) }
ASSERT(primary_sniff == 0x4ebc && secondary_sniff == 0x4ec0, "Classic sniff owners")
.data.last_sync_handle : { *(.data.last_sync_handle) }

.bss.lmp_calibrating ALIGN(4) (NOLOAD) : { *(.bss.lmp_calibrating) }
.bss.lmp_update_flags (NOLOAD) : { *(.bss.lmp_update_flags) }
ASSERT(SIZEOF(.bss.lmp_calibrating) == 1 && SIZEOF(.bss.lmp_update_flags) == 4,
       "Classic offset calibration and update state")
.bss.page_request (NOLOAD) : { *(.bss.page_request) }
.data.classic_device : { *(.data.classic_device) }
.bss.schedule_flags (NOLOAD) : { *(.bss.schedule_flags) }
.classic_rf_data : { *(.classic_rf_data) }
.bss.msbc_sequence (NOLOAD) : { *(.bss.msbc_sequence) }
.data.previous_voice_bank : { *(.data.previous_voice_bank) }

/* BR23 places .hi_timer before .app. SI has no intervening CPU timer,
 * system configuration or FAT registrations. */
.hi_timer ALIGN(4) : {
    static_hi_timer_begin = .;
    KEEP(*(.hi_timer))
    static_hi_timer_end = .;
}
ASSERT(ALIGNOF(.hi_timer) <= 4 && SIZEOF(.hi_timer) % 16 == 0,
       "Invalid BR23 high-priority timer registry")
.data.applications : {
    applications = .;
    KEEP(*(.app))
    applications_end = .;
}
ASSERT(ALIGNOF(.data.applications) <= 4 && SIZEOF(.data.applications) % 32 == 0,
       "Invalid BR23 application registry")
.data.allocator : { *(.mem_data) }
ASSERT(memory_ready == applications_end && heap_end - memory_ready == 4 &&
       heap_minimum - memory_ready == 8 && heap_available - memory_ready == 12 &&
       SIZEOF(.data.allocator) == 16,
       "BR23 allocator reset state")
__private_data = .;
.data.private : { *(.clock_data) *(.data .data.*) }
. = ALIGN(4);
__ram_size = ABSOLUTE(.);
