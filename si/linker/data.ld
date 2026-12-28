/* Reset copies this entire prefix from flash, including gaps and zero
 * state. Its variables stay where 3.6.0.5 has them, so that the comparisons
 * see the same addresses and the same free heap. */
ASSERT(. <= 0x28de, "RAM code overlaps the initialized data")
.data.idle_name 0x28de : { *(.data.idle_name) }
.os_data : { *(.os_data) }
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

.data.radio_config : {
    *(.data.radio_config) *(.data.controller_workers) *(.data.hci_info)
}

/* Initialized controller records alternate with zero-filled state. */
.ble_ll_data : { *(.ble_ll_data) }
.data.le_info : { *(.data.le_info) }
.bss.radio_scan (NOLOAD) : { *(.bss.le_current_radio) *(.bss.scan_turn) }
.bss.extra_window (NOLOAD) : { *(.bss.extra_window) }
.classic_lmp_data : { *(.classic_lmp_data) }
.data.last_sync_handle : { *(.data.last_sync_handle) }

.bss.lmp_calibrating ALIGN(4) (NOLOAD) : { *(.bss.lmp_calibrating) }
.bss.lmp_update_flags (NOLOAD) : { *(.bss.lmp_update_flags) }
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
__private_data = .;
.data.private : { *(.clock_data) *(.data .data.*) }
. = ALIGN(4);
__ram_size = ABSOLUTE(.);
