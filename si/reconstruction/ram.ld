__flash_start = 0x1e000c0;
/* The factory RAM copy ends at cfg_tool.bin. The component link has no
 * copy, but its memory monitor still needs the same flash boundary. */
__factory_cfg_start = 0x1e3541c;
__fixed_code_size = __factory_cfg_start - __flash_start - __ram_size;
__flash_end = __ram_load ? __ram_load : __flash_start + __fixed_code_size;
__ram_code_start = 0;
__irq_stack_guard = ALIGN(__ram_size, 32);
__irq_guard_size = 16;
__irq_stack_bottom = __irq_stack_guard + __irq_guard_size;
__irq_stack_top = __irq_stack_bottom + 2048;
__irq_stack_upper_guard = __irq_stack_top;
/* boot_accept records the handoff before reset clears the main BSS.
 * Drop the load offset inherited from the last initialized section. */
.bss.boot_info (__irq_stack_upper_guard + __irq_guard_size) (NOLOAD) : AT(ADDR(.bss.boot_info)) {
    *(.bss.boot_info)
}
__data_guard = __ram_code_start;
ASSERT(__irq_stack_top == 0x69b0, "BR23 interrupt stack")

/* Reset clears the main BSS up to, but excluding, the USB DMA buffers.
 * Several byte-sized controls each occupy a word-aligned slot. */
.bss.feedback ALIGN(32) (NOLOAD) : SUBALIGN(4) {
    *(.bss.feedback_ticks) *(.bss.feedback_left) *(.bss.feedback_right)
}
.bss.wake_samples (NOLOAD) : { *(.bss.wake_samples) }
.bss.board (NOLOAD) : {
    */link/bus.o(.bss.main_*)
    *(.bss.pattern_buffer) *(.bss.color_buffer) *(.bss.led_dma)
}
/* The pending ModeRecord occupies one word before the CRC lock. */
.bss.services ALIGN(8) (NOLOAD) : {
    *(.bss.next_mode)
    *(.bss.crc_lock) *(.bss.off_attempts) *(.bss.active_wake) *(.bss.nor_active)
    *(.bss.addresses) *(.bss.current_event) *(.bss.sd_image) *(.bss.timer_pool)
    *(.bss.config_regions) *(.bss.sbc_messages) *(.bss.sbc_state)
    *(.bss.tws_power_ticks) *(.bss.tws_call_sequence) *(.bss.current_activity)
    *(.bss.bt_address_text) *(.bss.update_buffer) *(.bss.wireless_level) *(.bss.usb_level)
}
ASSERT(next_mode == 0x6d38, "LED DMA moved pending mode")
.bss.wake ALIGN(4) (NOLOAD) : SUBALIGN(4) {
    *(.bss.wake_pins) *(.bss.sbc_bank) *(.bss.charge_attributes) *(.bss.input_attributes)
    *(.bss.tws_repeats) *(.bss.tws_esco_countdown)
}

/* The task and packet views share the controller workspace. Keep its
 * base fixed so that growing wake state cannot move it into radio RAM. */
.bss.controller (NOLOAD) : { *(.bss.controller_memory) }
ASSERT(controller_memory == 0x7310, "Wake state moved controller workspace")

/* Word-addressed bulk buffers shared with the Classic radio. */
.bss.classic_exchange 0x8d54 (NOLOAD) : { *(.bss.classic_exchange) }
.bss.acl 0xa95c (NOLOAD) : {
    *(.bss.acl_tx_pool)
    acl_tx_pool_end = .;
    *(.bss.acl_rx_pool)
    acl_rx_pool_end = .;
}
.bss.hci (NOLOAD) : {
    *(.bss.radio_trim) *(.bss.hci_transport) *(.bss.controller_pending)
    *(.bss.send_packet) *(.bss.hci_controller) *(.bss.command_memory)
}
.bss.le_layer 0xefac (NOLOAD) : { *(.bss.le_layer) }
.bss.le_event_memory (NOLOAD) : { *(.bss.le_event_memory) }
ASSERT(SIZEOF(.bss.le_event_memory) == 512, "LE event buffer")
.bss.le_requests (NOLOAD) : { *(.bss.le_request_rejected) *(.bss.le_accept_count) }
.bss.le_controller (NOLOAD) : { *(.bss.le_controller) }
ASSERT(SIZEOF(.bss.le_controller) == 0x2144, "LE exchange RAM and slot count")
.bss.links (NOLOAD) : {
    *(.bss.coexistence_timer) *(.bss.baseband) *(.bss.classic_rx_resumed) *(.bss.connections)
    */bluetooth/scan_retry.o(.bss.pending_*_scan)
    *(.bss.acl_rx_quotas) *(.bss.acl_tx_ready)
}

/* The first task initializes the delay lists. */
.bss.power ALIGN(16) (NOLOAD) : { *(.bss.power) *(.bss.mailboxes) }
.bss.task_lists (NOLOAD) : {
    *(.bss.ready_lists) *(.bss.delay_bank_a) *(.bss.delay_bank_b) *(.bss.pending_ready)
    *(.bss.terminated_tasks) *(.bss.suspended_tasks)
    *(.bss.delayed_tasks) *(.bss.overflow_tasks)
}
ASSERT(SIZEOF(.bss.task_lists) == 268 && pending_ready == 0x11764 &&
       delay_bank_a == 0x1173c && delay_bank_b == 0x11750 &&
       delayed_tasks == 0x117a0, "Scheduler list ABI")
.bss.kernel (NOLOAD) : {
    *(.bss.free_list) *(.bss.stacks) *(.bss.mmu_enabled)
    *(.bss.page_table) *(.bss.page_limit) *(.bss.page_pool)
    *(.bss.lock_depth) *(.bss.os_ticks) *(.bss.tick_client)
    *(.bss.sleep_cycles) *(.bss.paused_count) *(.bss.tick_paused)
}
ASSERT(stacks == 0x117b0 && page_pool == 0x11888, "Kernel startup state")
ASSERT(page_table == 0x11880 && page_limit == 0x11884, "MMU translation window")
.bss.clocks ALIGN(4) (NOLOAD) : SUBALIGN(4) {
    *(.bss.pll_rate) *(.bss.source_divider) *(.bss.flash_divider)
    *(.bss.system_divider) *(.bss.peripheral_divider) *(.bss.pll_source) *(.bss.pll_divider)
    *(.bss.scale_voltage) *(.bss.clock_profile) *(.bss.source_rate)
    */driver/clock.o(.bss.*_rate)
    *(.bss.requested_rate)
}

.bss.control_dma (NOLOAD) : { *(.bss.control_dma) }
.bss.usb_bulk (NOLOAD) : { *(.bss.usb_bulk) }
.bss.hid_rx (NOLOAD) : { *(.bss.hid_rx) }
.bss.usb_aux_tx (NOLOAD) : { *(.bss.usb_aux_tx) }
__heap_start = ABSOLUTE(.);
__mmu_table = 0x2c000;
__heap_end = __mmu_table - 0x100;
__heap_high_start = __mmu_table + 1536 * 2;
__heap_high_end = 0x2ff80;
ASSERT((__mmu_table & 0x3fff) == 0, "BR23 MMU table alignment")
