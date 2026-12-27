/* The reset entry copies one contiguous RAM image from flash. */
.data.idle_name 0x28de : AT(__ram_load + ADDR(.data.idle_name)) { *(.data.idle_name) }
.data.charger_config 0x2920 : AT(__ram_load + ADDR(.data.charger_config)) { *(.data.charger_config) }
.data.board_pins 0x2928 : AT(__ram_load + ADDR(.data.board_pins)) { *(.data.board_pins) }
.data.touch_delay 0x2930 : AT(__ram_load + ADDR(.data.touch_delay)) { *(.data.touch_delay) }
.data.reference_count 0x2932 : AT(__ram_load + ADDR(.data.reference_count)) { *(.data.reference_count) }
.data.charger_control 0x2934 : AT(__ram_load + ADDR(.data.charger_control)) { *(.data.charger_control) }
.data.wake_mask 0x2935 : AT(__ram_load + ADDR(.data.wake_mask)) { *(.data.wake_mask) }
.data.nor_clock 0x2938 : AT(__ram_load + ADDR(.data.nor_clock)) { *(.data.nor_clock) }
.data.active_apps 0x293c : AT(__ram_load + ADDR(.data.active_apps)) { *(.data.active_apps) }
.data.mounts 0x2944 : AT(__ram_load + ADDR(.data.mounts)) { *(.data.mounts) }
.data.tws_media_queue 0x294c : AT(__ram_load + ADDR(.data.tws_media_queue)) { *(.data.tws_media_queue) }
.data.idle_timer 0x2954 : AT(__ram_load + ADDR(.data.idle_timer)) { *(.data.idle_timer) }
.data.runtime 0x2960 : AT(__ram_load + ADDR(.data.runtime)) { *(.data.runtime) }
.data.sniff_window 0x2990 : AT(__ram_load + ADDR(.data.sniff_window)) { *(.data.sniff_window) }
.data.board 0x299c : AT(__ram_load + ADDR(.data.board)) { *(.data.board) }
.data.firmware_revision 0x29cc : AT(__ram_load + ADDR(.data.firmware_revision)) { *(.data.firmware_revision) }
.data.events 0x29e0 : AT(__ram_load + ADDR(.data.events)) { *(.data.events) }
.data.bluetooth_settings 0x2a04 : AT(__ram_load + ADDR(.data.bluetooth_settings)) { *(.data.bluetooth_settings) }
.data.mapping 0x2a35 : AT(__ram_load + ADDR(.data.mapping)) { *(.data.mapping) }
.data.patterns 0x2db9 : AT(__ram_load + ADDR(.data.patterns)) { *(.data.patterns) }
.data.radio_config 0x493c : AT(__ram_load + ADDR(.data.radio_config)) { *(.data.radio_config) }
.data.controller_workers 0x4d40 : AT(__ram_load + ADDR(.data.controller_workers)) { *(.data.controller_workers) }
.data.hci_info 0x4d58 : AT(__ram_load + ADDR(.data.hci_info)) { *(.data.hci_info) }
.data.le_info 0x4e04 : AT(__ram_load + ADDR(.data.le_info)) { *(.data.le_info) }
.data.last_sync_handle 0x4ec4 : AT(__ram_load + ADDR(.data.last_sync_handle)) { *(.data.last_sync_handle) }
.data.classic_device 0x4ee0 : AT(__ram_load + ADDR(.data.classic_device)) { *(.data.classic_device) }
.data.voice_state 0x4f70 : AT(__ram_load + ADDR(.data.voice_state)) { *(.data.voice_state) }
INCLUDE reconstruction/timers.ld
.data.applications 0x4f74 : AT(__ram_load + ADDR(.data.applications)) { *(.data.applications) }
.data.allocator 0x4fb4 : AT(__ram_load + ADDR(.data.allocator)) { *(.data.allocator) }
ASSERT(memory_ready == 0x4fb4 && heap_end == 0x4fb8 && heap_minimum == 0x4fbc &&
       heap_available == 0x4fc0 && SIZEOF(.data.allocator) == 16,
       "BR23 allocator reset state")
.data.clock_limits 0x6144 : AT(__ram_load + ADDR(.data.clock_limits)) { *(.data.clock_limits) }
