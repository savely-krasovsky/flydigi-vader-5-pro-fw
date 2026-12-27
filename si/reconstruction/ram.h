#ifndef SI_RAM_H
#define SI_RAM_H

#include "reconstruction/controller.h"

/* Both views start at the same address. Firmware tasks keep word-aligned
 * state here while the protocol encoders publish individual report bytes. */
union ControllerMemory {
    Controller state;
    uint8_t bytes[sizeof(Controller)];
};

#define controller (controller_memory.state)

_Static_assert(_Alignof(union ControllerMemory) == 4 &&
                   sizeof(union ControllerMemory) == sizeof(Controller),
               "controller RAM");
_Static_assert(
    offsetof(Controller, tws_power_samples) == 81 &&
        offsetof(Controller, tws_power_balance) == 3146 && offsetof(Controller, tws_data) == 1968 &&
        offsetof(Controller, tws_role) == 3138 && offsetof(Controller, tws_lmp_pending) == 3155 &&
        offsetof(Controller, tws_timer) == 3159 && offsetof(Controller, tws_requests) == 3161 &&
        offsetof(Controller, tws_rx_state) == 3163 && offsetof(Controller, tws_delay) == 3244 &&
        offsetof(Controller, tws_ready) == 3248 && offsetof(Controller, tws_pending) == 3260 &&
        offsetof(Controller, tws_connection) == 3276 && offsetof(Controller, tws_tx) == 3280 &&
        offsetof(Controller, tws_key_rx) == 82 && offsetof(Controller, tws_key_length) == 174 &&
        offsetof(Controller, tws_keys) == 1216 && offsetof(Controller, tws_link_pending) == 564 &&
        offsetof(Controller, tws_link_hash) == 568,
    "TWS key exchange");
_Static_assert(offsetof(Controller, connection_handle) == 88 &&
                   offsetof(Controller, peer_address) == 626 &&
                   offsetof(Controller, le_address) == 632,
               "HCI peer");
_Static_assert(sizeof(Controller) == 6712 && offsetof(Controller, mode) == 92, "controller");
_Static_assert(offsetof(Controller, lt) == 12 && offsetof(Controller, rt) == 13 &&
                   offsetof(Controller, buttons) == 288 && offsetof(Controller, wake_delay) == 152,
               "gamepad");
_Static_assert(offsetof(Controller, charger_wakeup) == 69 &&
                   offsetof(Controller, flash_pins) == 71 &&
                   offsetof(Controller, vd13_level) == 78 &&
                   offsetof(Controller, saved_divider) == 400,
               "power retention");
_Static_assert(offsetof(Controller, countdown) == 388 && offsetof(Controller, subsecond) == 396,
               "timer counters");
_Static_assert(offsetof(Controller, app_sequence) == 170 &&
                   offsetof(Controller, charge_status) == 336 &&
                   offsetof(Controller, app_lock) == 2284,
               "application manager");
_Static_assert(offsetof(Controller, timer_prescaler) == 972 &&
                   offsetof(Controller, timer_ready) == 2364,
               "timer service");
_Static_assert(offsetof(Controller, input_state) == 70 &&
                   offsetof(Controller, off_samples) == 162 &&
                   offsetof(Controller, full_samples) == 168 &&
                   offsetof(Controller, full_retry) == 368,
               "charger debounce");
_Static_assert(offsetof(Controller, on_input_wake) == 404 &&
                   offsetof(Controller, charge_active) == 516 &&
                   offsetof(Controller, charger) == 756 &&
                   offsetof(Controller, input_timer) == 764 &&
                   offsetof(Controller, full_timer) == 768,
               "charger polling");
_Static_assert(offsetof(Controller, timer_id) == 172, "timer sequence");
_Static_assert(offsetof(Controller, mass) == 228 && offsetof(Controller, mass_running) == 232 &&
                   offsetof(Controller, mass_transfer) == 820 &&
                   offsetof(Controller, usb_tx_done) == 840 &&
                   offsetof(Controller, usb_rx) == 860 && offsetof(Controller, usb_parts) == 880 &&
                   offsetof(Controller, mass_lock) == 2044,
               "USB class and endpoint dispatch");
_Static_assert(offsetof(Controller, usb_registration[USB_INTERFACES]) ==
                   offsetof(Controller, flash_device.references),
               "USB registration and flash reference overlap");
_Static_assert(offsetof(Controller, usb_idle) == 236 &&
                   offsetof(Controller, usb_port_state) == 240 &&
                   offsetof(Controller, hid_control) == 920,
               "USB idle vote");
_Static_assert(offsetof(Controller, endpoints) == 384 && offsetof(Controller, usb) == 412,
               "USB control workspace");
_Static_assert(offsetof(Controller, transfer) == 256 && offsetof(Controller, stage) == 276,
               "SPI gates");
_Static_assert(offsetof(Controller, report) == 260 && offsetof(Controller, receive) == 264,
               "SPI callbacks");
_Static_assert(offsetof(Controller, on_select) == 372 &&
                   offsetof(Controller, select_enabled) == 376 &&
                   offsetof(Controller, both_edges) == 380,
               "chip select");
_Static_assert(offsetof(Controller, flags) == 328 && offsetof(Controller, link_pending) == 340 &&
                   offsetof(Controller, input_power) == 348,
               "link");
_Static_assert(offsetof(Controller, startup_option) == 27 &&
                   offsetof(Controller, wake_variant) == 46,
               "startup settings");
_Static_assert(offsetof(Controller, stick_changed) == 24 &&
                   offsetof(Controller, home_ticks) == 136 &&
                   offsetof(Controller, previous_buttons) == 296 &&
                   offsetof(Controller, previous_sticks) == 300 &&
                   offsetof(Controller, gesture_latch) == 316 &&
                   offsetof(Controller, gesture_changed) == 320,
               "gamepad loop");
_Static_assert(offsetof(Controller, rumble) == 28 && offsetof(Controller, motor) == 304 &&
                   offsetof(Controller, rumble_override) == 312,
               "motor state");
_Static_assert(offsetof(Controller, motors) == 58 && offsetof(Controller, wireless_selected) == 61,
               "feedback");
_Static_assert(offsetof(Controller, mode_request) == 97 && offsetof(Controller, link_state) == 224,
               "mode");
_Static_assert(offsetof(Controller, model_loaded) == 284 && offsetof(Controller, mode_flags) == 360,
               "flags");
_Static_assert(offsetof(Controller, le_rx) == 420 && offsetof(Controller, le_tx) == 424,
               "LE DMA pools");
_Static_assert(offsetof(Controller, disconnect_pending) == 440 &&
                   offsetof(Controller, wired_requested) == 496,
               "requests");
_Static_assert(offsetof(Controller, host_ready) == 504 && offsetof(Controller, host) == 508,
               "HCI host state");
_Static_assert(offsetof(Controller, service_requested) == 512 &&
                   offsetof(Controller, flashplay.signature) == 1324 &&
                   offsetof(Controller, flashplay.flags) == 1325 &&
                   offsetof(Controller, flashplay.pair) == 1326,
               "service");
_Static_assert(offsetof(Controller, pending_mode) == 500, "mode request");
_Static_assert(offsetof(Controller, rc_warmup) == 79 && offsetof(Controller, rc_enabled) == 540 &&
                   offsetof(Controller, rc_source) == 544 &&
                   offsetof(Controller, rc_period) == 552 &&
                   offsetof(Controller, rc_frequency) == 556 &&
                   offsetof(Controller, rc_average) == 548 &&
                   offsetof(Controller, rc_ready) == 560 &&
                   offsetof(Controller, rc_history) == 3280 &&
                   offsetof(Controller, rc_history[1]) == 3284,
               "RC measurement");
_Static_assert(offsetof(Controller, motion) == 140 &&
                   offsetof(Controller, previous_active) == 572 &&
                   offsetof(Controller, history) == 578,
               "motion");
_Static_assert(offsetof(Controller, rumble_level) == 130 &&
                   offsetof(Controller, switch_usb) == 520 &&
                   offsetof(Controller, switch_rumble) == 804,
               "Switch rumble");
_Static_assert(offsetof(Controller, serial) == 682 && offsetof(Controller, sample) == 944, "Main");
_Static_assert(offsetof(Controller, colors) == 695 && offsetof(Controller, switch_user) == 1756 &&
                   offsetof(Controller, switch_factory) == 3444,
               "Switch flash");
_Static_assert(offsetof(Controller, animation_tick) == 134 &&
                   offsetof(Controller, bank_pending) == 280,
               "animation");
_Static_assert(offsetof(Controller, blend_end) == 996 && offsetof(Controller, blend_start) == 1026,
               "interpolation");
_Static_assert(offsetof(Controller, adc_slot) == 65 && offsetof(Controller, weak_level) == 66 &&
                   offsetof(Controller, adc_result) == 160 &&
                   offsetof(Controller, adc_scan.slots) == 1820 &&
                   offsetof(Controller, adc_scan.exclusive) == 1884 &&
                   offsetof(Controller, adc_samples) == 2860,
               "ADC scan and sample history");
_Static_assert(offsetof(Controller, playback) == 1892 && offsetof(Controller, rendered) == 1898,
               "playback");
_Static_assert(offsetof(Controller, leds) == 1928 && offsetof(Controller, animation_mode) == 1960,
               "LEDs");
_Static_assert(offsetof(Controller, phase) == 1964 && offsetof(Controller, active_pattern) == 4677,
               "active pattern");
_Static_assert(offsetof(Controller, led_ready) == 2124, "LED DMA semaphore");
_Static_assert(offsetof(Controller, test_address) == 614 && offsetof(Controller, settings) == 1056,
               "user settings");
_Static_assert(offsetof(Controller, identity) == 1120, "model cache");
_Static_assert(offsetof(Controller, radio_idle_until) == 416 &&
                   offsetof(Controller, radio_idle_active) == 1184 &&
                   offsetof(Controller, radio_idle) == 1188,
               "Classic idle activity");
_Static_assert(offsetof(Controller, alternate_peer) == 41 &&
                   offsetof(Controller, peer_delay) == 44 &&
                   offsetof(Controller, profile_mask) == 43 &&
                   offsetof(Controller, indicator_mask) == 50 &&
                   offsetof(Controller, saved_options) == 156,
               "profile selection");
_Static_assert(offsetof(Controller, stick_warmup) == 14 && offsetof(Controller, axes) == 650 &&
                   offsetof(Controller, sticks) == 658,
               "stick samples and calibration");
_Static_assert(offsetof(Controller, link_key) == 772 && offsetof(Controller, peers) == 2444 &&
                   offsetof(Controller, le_peers) == 5368 &&
                   offsetof(Controller, local_key) == 5890 &&
                   offsetof(Controller, identity_key) == 5906,
               "saved peers");
_Static_assert(offsetof(Controller, stick_index) == 16 && offsetof(Controller, stick_bytes) == 17 &&
                   offsetof(Controller, axis_history) == 1152,
               "local stick filter");
_Static_assert(offsetof(Controller, request_id) == 93 && offsetof(Controller, sdp_phase) == 94 &&
                   offsetof(Controller, sdp) == 196 && offsetof(Controller, sdp_record) == 456,
               "SDP session");
_Static_assert(offsetof(Controller, signal_id) == 89 && offsetof(Controller, channels) == 176 &&
                   offsetof(Controller, channel_argument) == 190 &&
                   offsetof(Controller, source_channel) == 192 &&
                   offsetof(Controller, classic_channel) == 216 &&
                   offsetof(Controller, hid_ready) == 444 &&
                   offsetof(Controller, acl_completed) == 448 &&
                   offsetof(Controller, acl_sent) == 452,
               "host channel state");
_Static_assert(offsetof(Controller, name_size) == 64 &&
                   offsetof(Controller, board_address) == 620 &&
                   offsetof(Controller, local_address) == 644 &&
                   offsetof(Controller, product) == 740 &&
                   offsetof(Controller, advertisement) == 1376,
               "board identity");
_Static_assert(
    offsetof(Controller, battery_level) == 22 && offsetof(Controller, peer_state) == 99 &&
        offsetof(Controller, indicator_period) == 107 && offsetof(Controller, usb_phase) == 120 &&
        offsetof(Controller, profile_dirty) == 324 && offsetof(Controller, report_flags) == 332 &&
        offsetof(Controller, reconnect) == 436 && offsetof(Controller, host_enabled) == 464 &&
        offsetof(Controller, report_mode) == 532 && offsetof(Controller, indicator_mode) == 536,
    "dongle startup");
_Static_assert(offsetof(Controller, hold_ticks) == 1088 && offsetof(Controller, chords) == 1248 &&
                   offsetof(Controller, mapping) == 2988 && offsetof(Controller, tracks) == 3636,
               "mapping cache");
_Static_assert(offsetof(Controller, usb_port) == 2 && offsetof(Controller, mapping_mode) == 131 &&
                   offsetof(Controller, validate) == 268 &&
                   offsetof(Controller, random_bytes) == 272 &&
                   offsetof(Controller, feedback) == 724 &&
                   offsetof(Controller, feedback_buttons) == 252,
               "dongle hooks");
_Static_assert(offsetof(Controller, low_windows) == 23 &&
                   offsetof(Controller, sample_time) == 124 &&
                   offsetof(Controller, battery_code) == 125 &&
                   offsetof(Controller, battery_sum) == 292,
               "battery history");
_Static_assert(
    offsetof(Controller, indicator_time) == 51 && offsetof(Controller, service_divider) == 56 &&
        offsetof(Controller, retry_phase) == 102 && offsetof(Controller, retry_action) == 104 &&
        offsetof(Controller, retry_delay) == 105 && offsetof(Controller, service_time) == 138 &&
        offsetof(Controller, reconnect_time) == 158 && offsetof(Controller, retry_ticks) == 218 &&
        offsetof(Controller, stopping) == 352,
    "user task");
_Static_assert(offsetof(Controller, input_paused_for_update) == 96 &&
                   offsetof(Controller, update_pause_count) == 356,
               "input pause during serial update");
_Static_assert(offsetof(Controller, connect_enabled) == 62 &&
                   offsetof(Controller, incoming_link) == 101 &&
                   offsetof(Controller, host_pending) == 460,
               "host setup");
_Static_assert(offsetof(Controller, le_peer_slot) == 86 &&
                   offsetof(Controller, advertising_step) == 87 &&
                   offsetof(Controller, le_request) == 210 &&
                   offsetof(Controller, le_handle) == 194 &&
                   offsetof(Controller, wireless_ready) == 488 &&
                   offsetof(Controller, touch_report_read) == 492 &&
                   offsetof(Controller, wired_requested) == 496,
               "advertising state");
_Static_assert(offsetof(Controller, smp) == 5752 && offsetof(Controller, local_key) == 5890,
               "SMP address and keys");
_Static_assert(offsetof(Controller, le_outstanding) == 5 &&
                   offsetof(Controller, peer_address_type) == 95 &&
                   offsetof(Controller, outstanding) == 106 &&
                   offsetof(Controller, le_subscribed) == 468,
               "host event state");
_Static_assert(offsetof(Controller, switch_mode) == 121 &&
                   offsetof(Controller, hid_length) == 122 &&
                   offsetof(Controller, switch_startup) == 128 &&
                   offsetof(Controller, imu_enabled) == 129 &&
                   offsetof(Controller, acl_timeout) == 364 &&
                   offsetof(Controller, switch_input) == 789 && offsetof(Controller, mcu) == 4364 &&
                   offsetof(Controller, nfc) == 108 && offsetof(Controller, tag) == 6172,
               "Switch reports");
_Static_assert(offsetof(Controller, spi_address) == 220 &&
                   offsetof(Controller, spi_length) == 126 &&
                   offsetof(Controller, mcu_mode) == 127 &&
                   offsetof(Controller, subcommand) == 123 &&
                   offsetof(Controller, reply_pending) == 524 &&
                   offsetof(Controller, suspend_reply) == 528,
               "Switch subcommands");
_Static_assert(offsetof(Controller, le_idle) == 132 && offsetof(Controller, att_channel) == 204 &&
                   offsetof(Controller, flashplay_input) == 708,
               "Flashplay transport");
_Static_assert(offsetof(Controller, hid_ready_mask) == 0 && offsetof(Controller, hid_bank) == 1 &&
                   offsetof(Controller, hid_output) == 1436 &&
                   offsetof(Controller, mcu_length) == 60 &&
                   offsetof(Controller, mcu_mailbox) == 2632 &&
                   offsetof(Controller, hid_mailbox) == 2732,
               "USB output banks");
_Static_assert(offsetof(Controller, hat) == 11 && offsetof(Controller, report_previous) == 1500 &&
                   offsetof(Controller, report_simple) == 1564 &&
                   offsetof(Controller, report_current) == 1628 &&
                   offsetof(Controller, report_work) == 1692,
               "gamepad reports");
_Static_assert(offsetof(Controller, restored_action) == 45 &&
                   offsetof(Controller, report_interval) == 47 &&
                   offsetof(Controller, report_delay) == 49 &&
                   offsetof(Controller, report_pending) == 344 &&
                   offsetof(Controller, switch_divider) == 63 &&
                   offsetof(Controller, mode_delay) == 150,
               "Bluetooth task");
/* These are linker symbols until the full RAM layout has owners. */
_Static_assert(offsetof(Controller, flash_device) == 900 &&
                   offsetof(Controller, flash_ready) == 1284,
               "flash device");
_Static_assert(offsetof(Controller, flash) == 1288 && offsetof(Controller, flash_lock) == 2204,
               "flash and access lock");

_Static_assert(offsetof(Controller, vm_busy) == 80 && offsetof(Controller, vm) == 5000, "VM");

_Static_assert(offsetof(Controller, update_result) == 3 &&
                   offsetof(Controller, update_status) == 4 &&
                   offsetof(Controller, update_alignment) == 85 &&
                   offsetof(Controller, update_ready) == 244 &&
                   offsetof(Controller, update_chunks) == 248 &&
                   offsetof(Controller, update) == 428 &&
                   offsetof(Controller, update_directory) == 432,
               "Update state");
_Static_assert(offsetof(Controller, fragment_sum) == 98 &&
                   offsetof(Controller, fragment_bytes) == 206 &&
                   offsetof(Controller, serial_length) == 208 &&
                   offsetof(Controller, serial_request) == 476 &&
                   offsetof(Controller, update_bytes) == 480 &&
                   offsetof(Controller, fragment_error) == 484,
               "LE serial state");
_Static_assert(offsetof(Controller, flashplay_length) == 57 &&
                   offsetof(Controller, flashplay_mailbox) == 2532 &&
                   offsetof(Controller, le_received) == 472 &&
                   offsetof(Controller, le_write) == 3852 && offsetof(Controller, le_reply) == 4108,
               "GATT command buffers");

extern ModeRecord next_mode;

#endif
