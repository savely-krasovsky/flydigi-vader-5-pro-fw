#include "link/dongle.h"
#include "bluetooth/channels.h"
#include "bluetooth/controller_task.h"
#include "bluetooth/host.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/radio_config.h"
#include "driver/board_io.h"
#include "driver/clock.h"
#include "driver/clock_lookup.h"
#include "driver/gpio.h"
#include "driver/p33.h"
#include "driver/random.h"
#include "input/gamepad.h"
#include "link/bluetooth.h"
#include "link/bus.h"
#include "link/peer.h"
#include "link/user.h"
#include "reconstruction/catalog.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"
#include "storage/profiles.h"
#include "storage/records.h"
#include "storage/user_config.h"
#include "switch/calibration.h"
#include "system/apps.h"
#include "system/task_config.h"
#include "usb/bus.h"
#include <string.h>

static void dongle_identify(void)
{
    memcpy(controller.board_address, startup.bluetooth.address, sizeof controller.board_address);
    memcpy(controller.local_address, controller.board_address, sizeof controller.local_address);
    memcpy(&controller.product, &catalog.serial_literals, sizeof controller.product);
    controller.name_size = sizeof catalog.advertised_name;
    memcpy(&controller.advertisement, &catalog.advertised_name, sizeof catalog.advertised_name);

    /* Each octet wraps independently. */
    memcpy(controller.le_address, controller.local_address, sizeof controller.le_address);
    controller.le_address[4] = controller.local_address[4] + 34;
    controller.le_address[5] = controller.local_address[5] + 34;
    le_set_public_address();
    gpio_pullup(USB_DP, false);
    gpio_pulldown(USB_DP, false);
    gpio_input(USB_DP);
    gpio_digital(USB_DP, true);
    gpio_pullup(USB_DM, false);
    gpio_pulldown(USB_DM, false);
    gpio_input(USB_DM);
    gpio_digital(USB_DM, true);
}

typedef struct {
    uint8_t signature, header[25];
    uint8_t center[STICK_AXES][2], low[STICK_AXES][2], high[STICK_AXES][2];
    uint8_t tail[4];
} StickRecord;

_Static_assert(sizeof(StickRecord) == 54 && offsetof(StickRecord, center) == 26,
               "stored stick calibration");

static void defaults(void)
{
    controller.flags = 0;
    controller.report_flags = 0;
    controller.mode = MODE_SWITCH;
    controller.host_ready = 0;
    controller.mode_delay = 0;
    controller.peer_state = 0;
    controller.wake_delay = 0;
    controller.reconnect = 0;
    controller.report_interval = 1;
    controller.buttons = 0;
    controller.usb_suspended = 0;
    controller.alternate_peer = 0;
    controller.connect_delay = 0;
    controller.mode_hold = 0;
    controller.profile_dirty = 0;
    controller.connection_handle = 0;
    controller.charge_status = 0;
    controller.saved_options[0] = 0;
    controller.battery_level = 160;
    controller.profile_mask = 15;
    controller.indicator_mode = 0;
    controller.link_pending = 0;
    controller.link_state = 0;
    controller.usb_phase = 0;
    controller.report_mode = 0;
    controller.startup_option = 4;
    startup.runtime.startup_slot = 0;
    controller.indicator_period = 25;
    controller.service_requested = 1;
    controller.report_pending = 0;
    controller.report_delay = 0;
    controller.host_enabled = 1;
    controller.rumble.kick[MOTOR_LEFT] = 0;
    controller.rumble.kick[MOTOR_RIGHT] = 0;
    controller.rumble.timeout[MOTOR_LEFT] = 0;
    controller.rumble.timeout[MOTOR_RIGHT] = 0;
    controller.rumble.request[MOTOR_LEFT] = 0;
    controller.rumble.request[MOTOR_RIGHT] = 0;
    controller.motor[MOTOR_LEFT].active = 0;
    controller.motor[MOTOR_RIGHT].active = 0;
    controller.rumble_override = 0;
    controller.rumble.profile = RUMBLE_DEFAULT;
}

static void restore_mode(SavedProfile profile)
{
    if (profile.signature != MODE_SIGNATURE)
        profile = (SavedProfile){.mode = MODE_SWITCH};

    controller.mode = profile.mode;
    controller.peer_option = profile.option;
    controller.alternate_peer = profile.alternate;

    /* Unknown modes keep the last peer even though the mode falls back
     * to Switch. An invalid signature selects the Switch peer instead. */
    const ClassicPeer *peer = profiles_lookup(profile.mode, profile.alternate);
    if (peer)
        copy_peer(peer);
    if (profile.mode == MODE_FIXED_CLOCK && !profile.alternate)
        controller.peer_option = 0;
    switch (profile.mode) {
        case MODE_FIXED_CLOCK:
            controller.profile_mask = profile.alternate ? 15 : 1;
            break;
        case MODE_SWITCH:
            break;
        case MODE_BLUETOOTH:
            controller.profile_mask = 3;
            break;
        case MODE_FLASHPLAY:
            controller.profile_mask = 15;
            break;
        default:
            controller.mode = MODE_SWITCH;
            controller.profile_mask = 15;
            break;
    }
}

static uint16_t sample(const uint8_t bytes[2])
{
    return bytes[0] | (bytes[1] << 8);
}

static void restore_calibration(const uint8_t data[sizeof(StickRecord)])
{
    controller.sticks_calibrated = data[offsetof(StickRecord, signature)] == MODE_SIGNATURE;
    if (controller.sticks_calibrated) {
        for (unsigned i = 0; i < STICK_AXES; i++) {
            controller.sticks.center[i] = sample(data + offsetof(StickRecord, center) + 2 * i);
            controller.sticks.low[i] = sample(data + offsetof(StickRecord, low) + 2 * i);
            controller.sticks.high[i] = sample(data + offsetof(StickRecord, high) + 2 * i);
        }
    }
}

static void dongle_restore(void)
{
    gamepad_sample();
    profiles_load_peers();
    controller.mode_flags = controller.buttons;
    switch_load_calibration();
    defaults();

    FlashplayProfile *flashplay = &controller.flashplay;
    records_read(RECORD_FLASHPLAY, flashplay, sizeof *flashplay);
    if (flashplay->signature != 0x55)
        memset(flashplay, 0, sizeof *flashplay);
    memcpy(controller.local_key, flashplay->local_key, sizeof controller.local_key);
    memcpy(controller.identity_key, flashplay->identity_key, sizeof controller.identity_key);

    /* Last peer, slot table and mode share the same input buffer. Short
     * reads leave the previous contents of the tail available to SI. */
    uint8_t calibration[sizeof(StickRecord)];
    uint8_t record[sizeof controller.peers];
    records_read(RECORD_LAST_PEER, record, sizeof(ClassicPeer));
    memcpy(controller.link_key, record, sizeof controller.link_key);
    memcpy(controller.peer_address, record + offsetof(ClassicPeer, address),
           sizeof controller.peer_address);
    records_read(RECORD_CLASSIC_PEERS, record, sizeof record);
    memcpy(controller.peers, record, sizeof record);
    records_read(RECORD_PROFILE, record, sizeof(SavedProfile));
    restore_mode((SavedProfile){record[0], record[1], record[2], record[3]});
    records_load_settings();
    records_read(RECORD_STICK_CALIBRATION, calibration, sizeof calibration);
    restore_calibration(calibration);
    records_read(RECORD_INPUT_OPTIONS, controller.saved_options, sizeof controller.saved_options);
    controller.stick_warmup = 0;
    controller.indicator_mask = 1;
    channels_reset();
}

static int dongle_random(uint8_t *output, uint8_t length)
{
    random_fill_words(output, length);
    return 1;
}

static void start_mapping(void)
{
    controller.validate = mapping_validate;
    controller.random_bytes = dongle_random;
    mapping_validate(&startup.mapping);
    memset(&controller.mapping, 0, sizeof controller.mapping);
    for (unsigned i = 0; i < sizeof controller.tracks / sizeof *controller.tracks; ++i)
        memset(&controller.tracks[i], 0, sizeof controller.tracks[i]);
    controller.mapping.motion_enabled = 1;
    mapping_index();
    controller.mapping_mode = 0;
    memset(&controller.feedback, UNBOUND, sizeof controller.feedback);
}

int dongle_transition(Application *app, AppState state, const Intent *intent)
{
    enum { START_SERVICE = 0x400001 };
    (void)app;
    if (state != APP_START || !intent || intent->action != ACTION_DONGLE)
        return 0;

    clock_set(catalog.literals.system_clock, 96000000);
    radio_set_clock(clock_lookup(catalog.literals.system_clock));
    p33_or(P3_ANA_CON2, 8);
    board_io_start();
    dongle_identify();
    dongle_restore();
    task_delay(1);

    event_register(2, usb_device_dispatch);
    controller.usb_port = 0;
    controller_launch();
    while (!controller_wait_ready())
        task_delay(2);

    bus_start();
    start_mapping();
    gamepad_sample();
    task_launch(user_task, catalog.user_name);
    task_post(catalog.user_name, START_SERVICE, 0, NULL);
    task_launch(host_task, catalog.stack_name);
    task_launch(bluetooth_task, catalog.bt_main_name);
    task_post(catalog.bt_main_name, BT_START, 0, NULL);
    return 0;
}
