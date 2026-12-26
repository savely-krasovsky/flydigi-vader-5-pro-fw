/* Offline component link. Keep reconstructed code separate from the
 * addresses of all imported services. No loader or reset vector here. */
INCLUDE reconstruction/imports.ld
ENTRY(command_receive)
__ram_load = 0;
SECTIONS
{
    .data.idle_name 0x28de : { *(.data.idle_name) }
    .data.charger_config 0x2920 : { *(.data.charger_config) }
    .data.board_pins 0x2928 : { *(.data.board_pins) }
    .data.touch_delay 0x2930 : { *(.data.touch_delay) }
    .data.reference_count 0x2932 : { *(.data.reference_count) }
    .data.charger_control 0x2934 : { *(.data.charger_control) }
    .data.wake_mask 0x2935 : { *(.data.wake_mask) }
    .data.nor_clock 0x2938 : { *(.data.nor_clock) }
    .data.active_apps 0x293c : { *(.data.active_apps) }
    .data.mounts 0x2944 : { *(.data.mounts) }
    .data.tws_media_queue 0x294c : { *(.data.tws_media_queue) }
    .data.idle_timer 0x2954 : { *(.data.idle_timer) }
    .data.startup_slot 0x2960 : { *(.data.startup_slot) }
    .data.activity_timer 0x2961 : { *(.data.activity_timer) }
    .data.le_signal_id 0x2962 : { *(.data.le_signal_id) }
    .data.main_version 0x2964 : { *(.data.main_version) }
    .data.jiffies 0x2968 : { *(.data.jiffies) }
    .data.high_ticks 0x296c : { *(.data.high_ticks) }
    .data.timer_queues 0x2970 : { *(.data.timer_queues) }
    .data.activities 0x2988 : { *(.data.activities) }
    .data.sniff_window 0x2990 : { *(.data.sniff_window) }
    .data.board 0x299c : { *(.data.board) }
    .data.firmware_revision 0x29cc : { *(.data.firmware_revision) }
    .data.events 0x29e0 : { *(.data.events) }
    .data.bluetooth_settings 0x2a04 : { *(.data.bluetooth_settings) }
    .data.mapping 0x2a35 : { *(.data.mapping) }
    .data.patterns 0x2db9 : { *(.data.patterns) }
    .data.radio_config 0x493c : { *(.data.radio_config) }
    .data.controller_workers 0x4d40 : { *(.data.controller_workers) }
    .data.hci_info 0x4d58 : { *(.data.hci_info) }
    .data.le_info 0x4e04 : { *(.data.le_info) }
    .data.last_sync_handle 0x4ec4 : { *(.data.last_sync_handle) }
    .data.classic_device 0x4ee0 : { *(.data.classic_device) }
    .data.voice_state 0x4f70 : { *(.data.voice_state) }
    .data.applications 0x4f74 : { *(.data.applications) }
    .data.clock_limits 0x6144 : { *(.data.clock_limits) }
    . = 0x40;
    INCLUDE reconstruction/ramcode.ld
    INCLUDE reconstruction/ram.ld
    .text 0x1e40000 : { *(.text .text.* .crypto_code .hmac_code .classic_lmp_auth_code .crypto_bigint_code .uECC_code .system.printf.text) }
    .tws_calls : { tws_calls_begin = .; *(.tws_calls) tws_calls_end = .; }
    .rodata : { *(.rodata .rodata.* .crypto_const .classic_lmp_auth_const .classic_lmp_const .uECC_const) }
}
