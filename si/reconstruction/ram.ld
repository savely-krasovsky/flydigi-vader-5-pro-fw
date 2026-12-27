/* The application registry ends where the allocator state begins. */
applications_end = ADDR(.data.applications) + SIZEOF(.data.applications);
/* Keep the shared addresses visible to DMA and the IRQ handlers. */
.bss.feedback_ticks 0x6a00 (NOLOAD) : { *(.bss.feedback_ticks) }
.bss.feedback_left 0x6a04 (NOLOAD) : { *(.bss.feedback_left) }
.bss.feedback_right 0x6a08 (NOLOAD) : { *(.bss.feedback_right) }
.bss.main_rx 0x6a0c (NOLOAD) : { *(.bss.main_rx) }
.bss.main_tx 0x6a2c (NOLOAD) : { *(.bss.main_tx) }
.bss.pattern_buffer 0x6a4c (NOLOAD) : { *(.bss.pattern_buffer) }
.bss.color_buffer 0x6bdc (NOLOAD) : { *(.bss.color_buffer) }
.bss.led_dma 0x6c40 (NOLOAD) : { *(.bss.led_dma) }
.bss.lock_depth 0x11964 (NOLOAD) : { *(.bss.lock_depth) }
__flash_start = 0x1e000c0;
__flash_end = 0x1e2f288;
__ram_code_start = 0;
__ram_code_end = 0x291c;
__irq_stack_guard = 0x61a0;
__irq_stack_bottom = __irq_stack_guard + 16;
__irq_stack_top = __irq_stack_bottom + 2048;
__irq_stack_upper_guard = __irq_stack_top;
__data_guard = __ram_code_start;
ASSERT(__irq_stack_top == 0x69b0, "BR23 interrupt stack")
.bss.os_ticks 0x11968 (NOLOAD) : { *(.bss.os_ticks) }
.bss.pll_rate 0x1197c (NOLOAD) : { *(.bss.pll_rate) }
.bss.source_divider 0x11980 (NOLOAD) : { *(.bss.source_divider) }
.bss.flash_divider 0x11984 (NOLOAD) : { *(.bss.flash_divider) }
.bss.system_divider 0x11988 (NOLOAD) : { *(.bss.system_divider) }
.bss.peripheral_divider 0x1198c (NOLOAD) : { *(.bss.peripheral_divider) }
.bss.pll_source 0x11990 (NOLOAD) : { *(.bss.pll_source) }
.bss.pll_divider 0x11994 (NOLOAD) : { *(.bss.pll_divider) }
.bss.scale_voltage 0x11998 (NOLOAD) : { *(.bss.scale_voltage) }
.bss.clock_profile 0x1199c (NOLOAD) : { *(.bss.clock_profile) }
.bss.source_rate 0x119a0 (NOLOAD) : { *(.bss.source_rate) }
.bss.system_rate 0x119a4 (NOLOAD) : { *(.bss.system_rate) }
.bss.peripheral_rate 0x119a8 (NOLOAD) : { *(.bss.peripheral_rate) }
.bss.timer_rate 0x119ac (NOLOAD) : { *(.bss.timer_rate) }
.bss.requested_rate 0x119b0 (NOLOAD) : { *(.bss.requested_rate) }

/* The scheduler variables start at zero. Reserve their RAM locations
 * separately from the two delay lists initialized by the first task. */
.bss.scheduler 0x28e4 (NOLOAD) : {
    *(.bss.task_count) *(.bss.running_tasks) *(.bss.scheduler_running)
    *(.bss.task_sequence) *(.bss.ready_mask) *(.bss.deleted_count)
    *(.bss.suspend_depth) *(.bss.next_deadline) *(.bss.scheduler_ticks)
    *(.bss.yield_pending) *(.bss.deferred_ticks) *(.bss.tick_wraps)
    *(.bss.selected_tasks)
}
ASSERT(SIZEOF(.bss.scheduler) == 52 && running_tasks == 0x28e8 &&
       ready_mask == 0x28f4 && scheduler_ticks == 0x2904 &&
       selected_tasks == 0x2914, "Scheduler ABI")
.bss.mailboxes 0x11694 (NOLOAD) : { *(.bss.mailboxes) }
.bss.task_lists 0x1169c (NOLOAD) : {
    *(.bss.ready_lists) *(.bss.delay_bank_a) *(.bss.delay_bank_b) *(.bss.pending_ready)
    *(.bss.terminated_tasks) *(.bss.suspended_tasks)
    *(.bss.delayed_tasks) *(.bss.overflow_tasks)
}
ASSERT(SIZEOF(.bss.task_lists) == 268 && pending_ready == 0x11764 &&
       delay_bank_a == 0x1173c && delay_bank_b == 0x11750 &&
       delayed_tasks == 0x117a0, "Scheduler list ABI")

/* Physical page pool, after the task stack reservations. */
.bss.free_list 0x117a8 (NOLOAD) : { *(.bss.free_list) }
.bss.stacks 0x117b0 (NOLOAD) : { *(.bss.stacks) }
.bss.mmu_enabled 0x1187c (NOLOAD) : { *(.bss.mmu_enabled) }
.bss.page_table 0x11880 (NOLOAD) : { *(.bss.page_table) }
.bss.page_limit 0x11884 (NOLOAD) : { *(.bss.page_limit) }
.bss.page_pool 0x11888 (NOLOAD) : { *(.bss.page_pool) }
ASSERT(stacks == 0x117b0 && page_pool == 0x11888, "Kernel startup state")
ASSERT(page_table == 0x11880 && page_limit == 0x11884, "MMU translation window")
__heap_start = 0x11b8e;
__mmu_table = 0x2c000;
__heap_end = __mmu_table - 0x100;
__heap_high_start = __mmu_table + 1536 * 2;
__heap_high_end = 0x2ff80;
ASSERT((__mmu_table & 0x3fff) == 0, "BR23 MMU table alignment")
.bss.idle_task 0x2918 (NOLOAD) : { *(.bss.idle_task) }
ASSERT(idle_task == 0x2918, "Idle task slot")
.bss.sleep_cycles 0x11970 (NOLOAD) : { *(.bss.sleep_cycles) }
.bss.paused_count 0x11974 (NOLOAD) : { *(.bss.paused_count) }
.bss.tick_paused 0x11978 (NOLOAD) : { *(.bss.tick_paused) }
.bss.power 0x11520 (NOLOAD) : { *(.bss.power) }
.bss.tick_client 0x1196c (NOLOAD) : { *(.bss.tick_client) }
.bss.current_event 0x6dec (NOLOAD) : { *(.bss.current_event) }
.bss.sd_image 0x6e00 (NOLOAD) : { *(.bss.sd_image) }
.bss.timer_pool 0x6e18 (NOLOAD) : { *(.bss.timer_pool) }
.bss.off_attempts 0x6d8c (NOLOAD) : { *(.bss.off_attempts) }
.bss.active_wake 0x6d90 (NOLOAD) : { *(.bss.active_wake) }
.bss.nor_active 0x6d94 (NOLOAD) : { *(.bss.nor_active) }
.bss.wake_pins 0x72dc (NOLOAD) : { *(.bss.wake_pins) }
.bss.charge_attributes 0x7300 (NOLOAD) : { *(.bss.charge_attributes) }
.bss.input_attributes 0x7304 (NOLOAD) : { *(.bss.input_attributes) }
.bss.tws_repeats 0x7308 (NOLOAD) : { *(.bss.tws_repeats) }
.bss.tws_esco_countdown 0x730c (NOLOAD) : { *(.bss.tws_esco_countdown) }
.bss.wake_samples 0x6a09 (NOLOAD) : { *(.bss.wake_samples) }
.bss.update_buffer 0x6ed8 (NOLOAD) : { *(.bss.update_buffer) }
.bss.wireless_level 0x72d8 (NOLOAD) : { *(.bss.wireless_level) }
.bss.usb_level 0x72d9 (NOLOAD) : { *(.bss.usb_level) }
.bss.crc_lock 0x6d3c (NOLOAD) : { *(.bss.crc_lock) }
.bss.addresses 0x6d98 (NOLOAD) : { *(.bss.addresses) }
.bss.config_regions 0x6e58 (NOLOAD) : { *(.bss.config_regions) }
.bss.sbc_messages 0x6e70 (NOLOAD) : { *(.bss.sbc_messages) }
.bss.sbc_state 0x6eb8 (NOLOAD) : { *(.bss.sbc_state) }
.bss.tws_power_ticks 0x6eba (NOLOAD) : { *(.bss.tws_power_ticks) }
.bss.tws_call_sequence 0x6ebc (NOLOAD) : { *(.bss.tws_call_sequence) }
.bss.sbc_bank 0x72fc (NOLOAD) : { *(.bss.sbc_bank) }
.bss.current_activity 0x6ec0 (NOLOAD) : { *(.bss.current_activity) }
.bss.bt_address_text 0x6ec4 (NOLOAD) : { *(.bss.bt_address_text) }
/* Word-addressed bulk buffers shared with the Classic radio. */
.bss.tx_memory 0xa95c (NOLOAD) : {
    acl_tx_pool = .;
    . += 3072;
    acl_tx_pool_end = .;
}
.bss.rx_memory 0xb55c (NOLOAD) : {
    acl_rx_pool = .;
    . += 12288;
    acl_rx_pool_end = .;
}
.bss.acl_rx_quotas 0x114c4 (NOLOAD) : { *(.bss.acl_rx_quotas) }
.bss.acl_tx_ready 0x114cc (NOLOAD) : { *(.bss.acl_tx_ready) }
.bss.hci_transport 0xe570 (NOLOAD) : { *(.bss.hci_transport) }
.bss.controller_pending 0xe574 (NOLOAD) : { *(.bss.controller_pending) }
.bss.send_packet 0xe578 (NOLOAD) : { *(.bss.send_packet) }
.bss.hci_controller 0xe57c (NOLOAD) : { *(.bss.hci_controller) }
.bss.command_memory 0xe5ac (NOLOAD) : { *(.bss.command_memory) }
.bss.advertising 0x4df8 (NOLOAD) : { *(.bss.advertising) }
.bss.le_default_length 0x4dfc (NOLOAD) : {
    *(.bss.le_suggested_tx_octets)
    *(.bss.le_suggested_tx_time)
    *(.bss.le_initial_tx_octets)
    *(.bss.le_initial_tx_time)
}
ASSERT(le_suggested_tx_octets == 0x4dfc && le_suggested_tx_time == 0x4dfe,
       "LE suggested data length")
ASSERT(le_initial_tx_octets == 0x4e00 && le_initial_tx_time == 0x4e02,
       "LE initial data length")
ASSERT(SIZEOF(.bss.le_default_length) == 8, "LE data length defaults")
.bss.le_current_radio 0x4eac (NOLOAD) : { *(.bss.le_current_radio) }
.bss.le_layer 0xefac (NOLOAD) : { *(.bss.le_layer) }
.bss.le_event_memory 0xefd8 (NOLOAD) : { *(.bss.le_event_memory) }
ASSERT(SIZEOF(.bss.le_event_memory) == 512, "LE event buffer")
.bss.le_request_rejected 0xf1d8 (NOLOAD) : { *(.bss.le_request_rejected) }
.bss.le_accept_count 0xf1dc (NOLOAD) : { *(.bss.le_accept_count) }
.bss.le_controller 0xf1e0 (NOLOAD) : { *(.bss.le_controller) }
ASSERT(SIZEOF(.bss.le_controller) == 0x2144, "LE exchange RAM and slot count")
.bss.classic_rx_resumed 0x11390 (NOLOAD) : { *(.bss.classic_rx_resumed) }
.bss.connections 0x11394 (NOLOAD) : { *(.bss.connections) }
.bss.scan_turn 0x4eb0 (NOLOAD) : { *(.bss.scan_turn) }
.bss.page_scan 0x4f60 (NOLOAD) : { *(.bss.page_scan) }
.bss.inquiry_scan 0x4f68 (NOLOAD) : { *(.bss.inquiry_scan) }
.bss.baseband 0x11328 (NOLOAD) : { *(.bss.baseband) }
.bss.classic_exchange 0x8d54 (NOLOAD) : { *(.bss.classic_exchange) }
.bss.schedule_flags 0x4f58 (NOLOAD) : { *(.bss.schedule_flags) }
.bss.coexistence_timer 0x11324 (NOLOAD) : { *(.bss.coexistence_timer) }
.bss.extra_window 0x4eb4 (NOLOAD) : { *(.bss.extra_window) }
.bss.page 0x4f5c (NOLOAD) : { *(.bss.page) }
.bss.inquiry 0x4f64 (NOLOAD) : { *(.bss.inquiry) }
.bss.random_page 0x4f6c (NOLOAD) : { *(.bss.random_page) }
.bss.radio_trim 0xe55c (NOLOAD) : { *(.bss.radio_trim) }
.bss.page_request 0x4ed0 (NOLOAD) : { *(.bss.page_request) }
.bss.pending_page_scan 0x114b4 (NOLOAD) : { *(.bss.pending_page_scan) }
.bss.pending_inquiry_scan 0x114bc (NOLOAD) : { *(.bss.pending_inquiry_scan) }
.bss.sniff_links 0x4ebc (NOLOAD) : { *(.bss.primary_sniff) *(.bss.secondary_sniff) }
ASSERT(primary_sniff == 0x4ebc && secondary_sniff == 0x4ec0, "Classic sniff owners")
.bss.lmp_calibrating 0x4ec8 (NOLOAD) : { *(.bss.lmp_calibrating) }
.bss.lmp_update_flags 0x4ecc (NOLOAD) : { *(.bss.lmp_update_flags) }
ASSERT(SIZEOF(.bss.lmp_calibrating) == 1 && SIZEOF(.bss.lmp_update_flags) == 4,
       "Classic offset calibration and update state")
.bss.active_sniff_links 0x4eb8 (NOLOAD) : { *(.bss.active_sniff_links) }
.bss.control_dma 0x119b4 (NOLOAD) : { *(.bss.control_dma) }
.bss.usb_bulk 0x119f8 (NOLOAD) : { *(.bss.usb_bulk) }
.bss.hid_rx 0x11b08 (NOLOAD) : { *(.bss.hid_rx) }
.bss.usb_aux_tx 0x11b4c (NOLOAD) : { *(.bss.usb_aux_tx) }

/* The startup path uses the beginning of initialized data as a base. */
startup = ADDR(.data.runtime);
ASSERT(patterns == 0x2db9 && startup == 0x2960 && SIZEOF(.data.patterns) == 7040, "Lighting pattern banks")
