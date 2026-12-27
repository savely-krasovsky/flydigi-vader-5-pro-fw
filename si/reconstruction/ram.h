#ifndef SI_RAM_H
#define SI_RAM_H

#include "base/wire.h"
#include "bluetooth/hci.h"
#include "bluetooth/activity.h"
#include "bluetooth/att.h"
#include "bluetooth/channels.h"
#include "bluetooth/smp.h"
#include "bluetooth/serial.h"
#include "bluetooth/services.h"
#include "bluetooth/transport.h"
#include "bluetooth/tws_data.h"
#include "bluetooth/packet_pool.h"
#include "driver/adc.h"
#include "driver/charger.h"
#include "driver/flash.h"
#include "system/mutex.h"
#include "system/device.h"
#include "driver/sfc.h"
#include "storage/user_config.h"
#include "feedback/rumble.h"
#include "input/motion.h"
#include "input/reports.h"
#include "input/stick.h"
#include "lighting/animation.h"
#include "link/bus.h"
#include "link/dongle.h"
#include "link/frame.h"
#include "profile/mapping.h"
#include "profile/report.h"
#include "storage/profiles.h"
#include "storage/records.h"
#include "storage/update.h"
#include "storage/vm.h"
#include "switch/calibration.h"
#include "switch/rumble.h"
#include "switch/report.h"
#include "system/semaphore.h"
#include "usb/bus.h"
#include "usb/mass.h"
#include <stdbool.h>
#include "usb/media.h"

/* The argument shared with the original tasks and interrupt handlers.
 * Gaps reserve their existing addresses. Recovered code never indexes a gap.
 * Only the prefix through the last field used here is described. */
typedef struct {
    uint8_t hid_ready_mask, hid_bank, usb_port, update_result, update_status, le_outstanding,
        touch_alternate, axis_directions[2];
    uint8_t bank, next_bank;
    uint8_t hat;
    uint8_t lt, rt;
    uint8_t stick_warmup, sticks_calibrated;
    uint8_t stick_index, stick_bytes[STICK_AXES];
    uint8_t battery_samples, battery_level, low_windows, stick_changed, previous_lt, previous_rt;
    uint8_t startup_option;
    Rumble rumble;
    uint8_t alternate_peer, peer_option, profile_mask;
    uint8_t peer_delay, restored_action;
    uint8_t wake_variant;
    uint8_t report_interval, mode_hold, report_delay, indicator_mask;
    uint8_t indicator_time, charge_samples, charge_level;
    uint8_t indicator_ticks, indicator_reverse, service_divider, flashplay_length;
    uint8_t motors[MOTOR_COUNT];
    uint8_t mcu_length;
    uint8_t wireless_selected;
    uint8_t connect_enabled, switch_divider, name_size;
    uint8_t adc_slot, weak_level;
    uint8_t charger_control1, charger_control2, charger_wakeup;
    uint8_t input_state;
    FlashPins flash_pins;
    uint8_t vd13_level;
    uint8_t rc_warmup;
    volatile uint8_t vm_busy;
    uint8_t tws_power_samples, tws_key_rx, tws_key_tx, tws_key_bank;
    uint8_t update_alignment, le_peer_slot, advertising_step;
    uint8_t connection_handle;
    uint8_t signal_id, control_state, interrupt_state;
    uint8_t mode;
    uint8_t request_id, sdp_phase, peer_address_type, usb_suspended;
    uint8_t mode_request;
    uint8_t fragment_sum, peer_state, channel_service, incoming_link;
    uint8_t retry_phase, control_ready, retry_action, retry_delay, outstanding, indicator_period;
    NfcTransfer nfc;
    uint8_t usb_phase, switch_mode, hid_length, subcommand;
    uint8_t sample_time, battery_code, spi_length, mcu_mode, switch_startup, imu_enabled;
    uint8_t rumble_level;
    uint8_t mapping_mode;
    uint16_t le_idle;
    uint16_t animation_tick;
    uint16_t home_ticks;
    uint16_t service_time;
    MotionReading motion;
    uint16_t mode_delay;
    uint16_t wake_delay;
    uint16_t connect_delay;
    uint8_t saved_options[2];
    uint16_t reconnect_time;
    volatile uint16_t adc_result;
    uint16_t off_samples, keep_samples, input_samples, full_samples;
    uint16_t app_sequence;
    volatile uint16_t timer_id;
    uint8_t tws_key_length[2];
    Channels channels;
    uint16_t channel_argument, source_channel;
    LeHandle le_handle;
    SdpTransfer sdp;
    uint16_t att_channel;
    uint16_t fragment_bytes, serial_length;
    LeRequest le_request;
    uint16_t classic_channel;
    uint16_t retry_ticks;
    uint16_t spi_address;
    uint8_t before_link[2];
    uint8_t link_state;
    uint8_t before_mass[3];
    MassStorage *mass;
    uint8_t mass_running, before_usb[3];
    volatile uint32_t usb_idle;
    UsbPort usb_port_state;
    volatile uint8_t update_ready;
    uint8_t before_update_chunks[3];
    uint32_t update_chunks;
    uint32_t feedback_buttons;
    volatile BusPhase transfer;
    /* Startup installs one target per slot. The linked factory code tests
     * each slot and calls the corresponding function directly. */
    FrameResult (*report)(void);
    void (*receive)(const Frame *, unsigned);
    void (*validate)(const Mapping *);
    int (*random_bytes)(uint8_t *, uint8_t);
    void (*stage)(const void *, unsigned);
    uint8_t bank_pending;
    uint8_t before_model[3];
    uint8_t model_loaded;
    uint8_t before_buttons[3];
    uint32_t buttons;
    uint32_t battery_sum;
    uint32_t previous_buttons;
    uint32_t previous_sticks;
    MotorLatch motor[MOTOR_COUNT];
    uint8_t rumble_override;
    uint8_t before_gesture[3], gesture_latch, before_gesture_changed[3];
    uint8_t gesture_changed, before_dirty[3], profile_dirty, before_flags[3];
    uint32_t flags;
    /* Shared by the USB, Bluetooth host and gamepad workers. */
    volatile uint32_t report_flags;
    ChargeStatus charge_status;
    uint8_t link_pending, before_report[3], report_pending, before_connection[3];
    uint8_t input_power;
    uint8_t before_stop[3], stopping;
    uint32_t suspend_ticks;
    uint32_t mode_flags;
    int32_t acl_timeout;
    uint8_t full_retry;
    uint8_t before_select[3];
    void (*on_select)(void);
    uint8_t select_enabled;
    uint8_t before_edge[3];
    uint8_t both_edges;
    uint8_t before_endpoints[3];
    UsbEndpoints *endpoints[1];
    volatile uint32_t countdown, centiseconds, subsecond;

    uint32_t saved_divider;
    void (*on_input_wake)(void);
    void (*on_full_wake)(void);
    UsbWorkspace *usb;
    uint32_t radio_idle_until;
    PacketPool *le_rx, *le_tx;
    Update *update;
    uint32_t update_directory;
    uint8_t reconnect, before_disconnect[3];
    uint8_t disconnect_pending;
    uint8_t before_hid[3];
    uint8_t hid_ready;
    uint32_t acl_completed, acl_sent;
    const uint8_t *sdp_record;
    uint8_t host_pending, before_host_enabled[3], host_enabled, before_subscribed[3], le_subscribed,
        before_received[3], le_received, before_serial[3];
    const SerialFrame *serial_request;
    uint32_t update_bytes;
    uint8_t fragment_error, before_wireless_ready[3], wireless_ready, before_touch_read[3],
        touch_report_read, before_wired[3];
    uint8_t wired_requested;
    uint8_t before_pending[3];
    uint32_t pending_mode;
    uint8_t host_ready;
    HciHost *host;
    uint8_t service_requested;
    uint8_t before_charge[3];
    uint8_t charge_active;
    uint8_t before_switch_usb[3];
    uint8_t switch_usb;
    uint8_t before_reply[3], reply_pending, before_suspend_reply[3], suspend_reply;
    uint8_t before_report_mode[3], report_mode, before_indicator[3], indicator_mode, before_rc[3];
    uint8_t rc_enabled;
    uint8_t before_rc_source[3];
    bool rc_source;
    uint8_t before_average[3];
    uint8_t rc_average;
    uint32_t rc_period, rc_frequency;
    void (*rc_ready)(void);
    uint8_t tws_link_pending;
    uint32_t tws_link_hash;
    uint8_t previous_active[TRACK_COUNT];
    MotionHistory history;
    uint8_t test_address[6];
    uint8_t board_address[6];
    uint8_t peer_address[6];
    uint8_t le_address[6];
    uint8_t remote_address[6], local_address[6];
    uint16_t axes[STICK_AXES];
    StickCalibration sticks;
    uint8_t serial[SERIAL_SIZE];
    SwitchColors colors;
    FlashplayInput flashplay_input;
    FeedbackProfile feedback;
    ProductInfo product;
    const ChargerConfig *charger;
    uint8_t charger_online, charger_ready;
    volatile uint32_t input_timer, full_timer;
    uint8_t link_key[16];
    uint8_t before_switch_input;
    SwitchState switch_input;
    uint8_t switch_vibration[2], before_switch_rumble[4];
    RumblePacket switch_rumble;
    uint8_t before_mass_transfer[6];
    MassTransfer mass_transfer;
    UsbCompletion usb_tx_done[USB_ENDPOINTS + 1], usb_rx[USB_ENDPOINTS + 1];
    /* The descriptor builder reads five callbacks. Registration also
     * accepts slot five, which shares the flash device's reference word. */
    union {
        struct {
            UsbPart usb_parts[1][USB_INTERFACES];
            Device flash_device;
        };
        UsbPart usb_registration[USB_INTERFACES + 1];
    };
    UsbDevice hid_control;
    MainSample sample;
    uint8_t before_timer[4];
    uint32_t timer_prescaler, timer_period;
    uint8_t before_blend[16];
    Color blend_end[LED_COUNT], blend_start[LED_COUNT];
    UserSettings settings;
    uint8_t hold_ticks[BUTTON_SOURCES];
    ModelRecord identity;
    int16_t axis_history[STICK_AXES][STICK_SAMPLES];
    uint8_t radio_idle_active;
    RadioActivity radio_idle;
    uint8_t tws_keys[2][16];
    Chord chords[CHORD_SOURCES];
    uint8_t flash_ready;
    FlashState flash;
    FlashplayProfile flashplay;
    AdvertisedName advertisement;
    uint8_t before_reports[39];
    uint8_t hid_output[USB_PACKET_SIZE];
    GamepadReport report_previous, report_simple, report_current, report_work;
    SwitchUser switch_user;
    AdcScan adc_scan;
    Playback playback;
    Color rendered[LED_COUNT];
    LedColor leds[LED_COUNT];
    AnimationMode animation_mode;
    AnimationPhase phase;
    TwsDataState tws_data;
    Mutex mass_lock;
    Semaphore led_ready;
    Mutex flash_lock;
    Mutex app_lock;
    Semaphore timer_ready;
    ClassicPeer peers[PROFILE_COUNT];
    uint8_t flashplay_mailbox[100];
    uint8_t mcu_mailbox[100];
    uint8_t hid_mailbox[2][USB_PACKET_SIZE];
    uint16_t adc_samples[ADC_CHANNELS][ADC_SAMPLES];
    MappingState mapping;
    uint8_t before_tws_role[2], tws_role, tws_reason;
    uint8_t before_tws_balance[6], tws_power_balance, tws_state;
    uint8_t before_lmp_pending[7], tws_lmp_pending, tws_interval;
    uint8_t before_tws_timer[2], tws_timer, before_tws_requests, tws_requests;
    uint8_t before_tws_rx, tws_rx_state, before_tws_delay[80];
    uint32_t tws_delay;
    Semaphore *tws_ready;
    uint8_t before_tws_pending[8];
    ListHead tws_pending;
    uint8_t before_tws_connection[8];
    struct LmpConnection *tws_connection;
    /* Without an averaging window the RC interrupt writes the word
     * immediately preceding the sample array, also used by TWS. */
    union {
        uint32_t rc_history[21];
        BufferPool *tws_tx;
    };
    uint8_t before_factory_calibration[80];
    SwitchFactory switch_factory;
    MotionTrack tracks[TRACK_COUNT];
    SerialFrame le_write, le_reply;
    McuResponse mcu;
    uint8_t before_pattern;
    Pattern active_pattern;
    VmState vm;
    LePeer le_peers[LE_PEERS];
    uint8_t before_pairing[4];
    SmpState smp;
    uint8_t local_key[16], identity_key[16];
    uint8_t before_tag[250];
    uint8_t tag[NFC_TAG_SIZE];
} Controller;

enum {
    USB_HOST = 1u << 7,
    PEER_LINKED = 1u << 13,
    VENDOR_SESSION = 1u << 15,
    RESUME_CLASSIC = 1u << 27,
    CONNECT_REQUEST = 1u << 16,
    SWITCH_PAGE = 1u << 19,
    PEER_CONNECTING = 1u << 20,
    RETRY_DISCONNECT = 1u << 29
};
enum { SWITCH_DETACH = 1u << 18, SWITCH_SUSPEND = 1u << 19 };
enum { INCOMING_CONNECTION = 1, OUTGOING_CONNECTION = 17 };
enum { RETRY_CONNECT = 1, RETRY_PAGE = 2, RETRY_WAIT = 3 };

typedef enum {
    MODE_XINPUT = 10,
    MODE_HID = 11,
    MODE_USB_COMPOSITE = 12,
    MODE_FIXED_CLOCK = 15,
    MODE_SWITCH = 18,
    MODE_BLUETOOTH,
    MODE_FLASHPLAY
} ControllerMode;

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
_Static_assert(offsetof(Controller, flags) == 328 && offsetof(Controller, input_power) == 348,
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
        offsetof(Controller, stopping) == 352 && offsetof(Controller, suspend_ticks) == 356,
    "user task");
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

extern Controller controller;
extern ModeRecord next_mode;

#endif
