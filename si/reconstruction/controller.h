#ifndef SI_CONTROLLER_H
#define SI_CONTROLLER_H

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
    uint8_t request_id, sdp_phase, peer_address_type;
    /* Serial image transfer can pause the input loop while USB stays configured. */
    uint8_t input_paused_for_update;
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
    uint32_t update_pause_count;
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

/* The linker supplies the shared controller RAM. Native packet encoders
 * only require the address and the layout of the published fields. */
extern union ControllerMemory controller_memory;

static inline Controller *controller_workspace(void)
{
    return (void *)&controller_memory;
}

#endif
