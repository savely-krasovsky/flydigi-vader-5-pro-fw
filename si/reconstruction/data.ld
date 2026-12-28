/* Reset copies this entire prefix from flash, including gaps and zero
 * state. Keep the uninitialized slots separate from alignment padding. */
.data.idle_name : AT(__ram_load + ADDR(.data.idle_name)) { *(.data.idle_name) }
.bss.scheduler (NOLOAD) : {
    *(.bss.task_count) *(.bss.running_tasks) *(.bss.scheduler_running)
    *(.bss.task_sequence) *(.bss.ready_mask) *(.bss.deleted_count)
    *(.bss.suspend_depth) *(.bss.next_deadline) *(.bss.scheduler_ticks)
    *(.bss.yield_pending) *(.bss.deferred_ticks) *(.bss.tick_wraps)
    *(.bss.selected_tasks)
}
ASSERT(SIZEOF(.bss.scheduler) == 52 && running_tasks == 0x28e8 &&
       ready_mask == 0x28f4 && scheduler_ticks == 0x2904 &&
       selected_tasks == 0x2914, "Scheduler ABI")
.bss.idle_task (NOLOAD) : { *(.bss.idle_task) }
ASSERT(idle_task == 0x2918, "Idle task slot")
__ram_code_end = ABSOLUTE(.);

.data.board_config ALIGN(16) : AT(__ram_load + ADDR(.data.board_config)) {
    *(.data.charger_config) *(.data.board_pins) *(.data.touch_delay) *(.data.reference_count)
    *(.data.charger_control) *(.data.wake_mask) *(.data.nor_clock)
    *(.data.active_apps) *(.data.mounts) *(.data.tws_media_queue) *(.data.idle_timer)
}
.data.runtime ALIGN(16) : AT(__ram_load + ADDR(.data.runtime)) {
    startup = .;
    *(.data.runtime) *(.data.sniff_window) *(.data.board) *(.data.firmware_revision)
    *(.data.events) *(.data.bluetooth_settings) *(.data.mapping)
}
.data.patterns : AT(__ram_load + ADDR(.data.patterns)) { *(.data.patterns) }
ASSERT(patterns == 0x2db9 && startup == 0x2960 && SIZEOF(.data.patterns) == 7040, "Lighting pattern banks")

.data.radio_config : AT(__ram_load + ADDR(.data.radio_config)) {
    *(.data.radio_config) *(.data.controller_workers) *(.data.hci_info)
}

/* Initialized controller records alternate with zero-filled state. */
.bss.advertising (NOLOAD) : { *(.bss.advertising) }
.bss.le_default_length (NOLOAD) : {
    *(.bss.le_suggested_tx_octets) *(.bss.le_suggested_tx_time)
    *(.bss.le_initial_tx_octets) *(.bss.le_initial_tx_time)
}
ASSERT(le_suggested_tx_octets == 0x4dfc && le_suggested_tx_time == 0x4dfe,
       "LE suggested data length")
ASSERT(le_initial_tx_octets == 0x4e00 && le_initial_tx_time == 0x4e02,
       "LE initial data length")
ASSERT(SIZEOF(.bss.le_default_length) == 8, "LE data length defaults")
.data.le_info : AT(__ram_load + ADDR(.data.le_info)) { *(.data.le_info) }
.bss.radio_scan (NOLOAD) : { *(.bss.le_current_radio) *(.bss.scan_turn) }
.bss.window (NOLOAD) : { *(.bss.extra_window) *(.bss.active_sniff_links) }
.bss.sniff_links (NOLOAD) : { *(.bss.primary_sniff) *(.bss.secondary_sniff) }
ASSERT(primary_sniff == 0x4ebc && secondary_sniff == 0x4ec0, "Classic sniff owners")
.data.last_sync_handle : AT(__ram_load + ADDR(.data.last_sync_handle)) { *(.data.last_sync_handle) }

.bss.lmp_calibrating ALIGN(4) (NOLOAD) : { *(.bss.lmp_calibrating) }
.bss.lmp_update_flags (NOLOAD) : { *(.bss.lmp_update_flags) }
ASSERT(SIZEOF(.bss.lmp_calibrating) == 1 && SIZEOF(.bss.lmp_update_flags) == 4,
       "Classic offset calibration and update state")
.bss.page_request (NOLOAD) : { *(.bss.page_request) }
.data.classic_device : AT(__ram_load + ADDR(.data.classic_device)) { *(.data.classic_device) }
.bss.schedule_flags (NOLOAD) : { *(.bss.schedule_flags) }
.bss.discovery (NOLOAD) : {
    *(.bss.page) *(.bss.page_scan) *(.bss.inquiry) *(.bss.inquiry_scan) *(.bss.random_page)
}
.data.voice_state : AT(__ram_load + ADDR(.data.voice_state)) { *(.data.voice_state) }

/* The SDK emits static high-priority timers immediately before the
 * application registry. No timer is registered at link time here. */
.hi_timer ALIGN(4) : AT(__ram_load + ADDR(.hi_timer)) {
    static_hi_timer_begin = .;
    KEEP(*(.hi_timer))
    static_hi_timer_end = .;
}
ASSERT(SIZEOF(.hi_timer) == 0, "Unexpected high-priority timers")
.data.applications : AT(__ram_load + ADDR(.data.applications)) {
    *(.data.applications)
    applications_end = .;
}
.data.allocator : AT(__ram_load + ADDR(.data.allocator)) { *(.data.allocator) }
ASSERT(memory_ready == 0x4fb4 && heap_end == 0x4fb8 && heap_minimum == 0x4fbc &&
       heap_available == 0x4fc0 && SIZEOF(.data.allocator) == 16,
       "BR23 allocator reset state")

/* Preserve the private-data window before the final clock table. */
.data.clock_limits 0x6144 : AT(__ram_load + ADDR(.data.clock_limits)) { *(.data.clock_limits) }
__ram_size = ABSOLUTE(.);
