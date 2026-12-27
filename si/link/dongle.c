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
#include "driver/usb_pad.h"
#include "driver/p33.h"
#include "driver/random.h"
#include "input/gamepad.h"
#include "link/bluetooth.h"
#include "link/bus_start.h"
#include "link/peer.h"
#include "link/user.h"
#include "reconstruction/catalog.h"
#include "reconstruction/initial.h"
#include "reconstruction/controller.h"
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
    Controller *pad = controller_workspace();
    memcpy(pad->board_address, startup.bluetooth.address, sizeof pad->board_address);
    memcpy(pad->local_address, pad->board_address, sizeof pad->local_address);
    memcpy(&pad->product, &catalog.serial_literals, sizeof pad->product);
    pad->name_size = sizeof catalog.advertised_name;
    memcpy(&pad->advertisement, &catalog.advertised_name, sizeof catalog.advertised_name);

    /* Each octet wraps independently. */
    memcpy(pad->le_address, pad->local_address, sizeof pad->le_address);
    pad->le_address[4] = pad->local_address[4] + 34;
    pad->le_address[5] = pad->local_address[5] + 34;
    le_set_public_address();
    USB_PAD_SET(USB_DP, USB_PAD_PULLUP, false);
    USB_PAD_SET(USB_DP, USB_PAD_PULLDOWN, false);
    USB_PAD_GPIO_MODE();
    USB_PAD_SET(USB_DP, USB_PAD_INPUT, true);
    USB_PAD_SET(USB_DP, USB_PAD_DIGITAL, true);
    USB_PAD_SET(USB_DM, USB_PAD_PULLUP, false);
    USB_PAD_SET(USB_DM, USB_PAD_PULLDOWN, false);
    USB_PAD_GPIO_MODE();
    USB_PAD_SET(USB_DM, USB_PAD_INPUT, true);
    USB_PAD_SET(USB_DM, USB_PAD_DIGITAL, true);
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
    Controller *pad = controller_workspace();
    pad->flags = 0;
    pad->report_flags = 0;
    pad->mode = MODE_SWITCH;
    pad->host_ready = 0;
    pad->mode_delay = 0;
    pad->peer_state = 0;
    pad->reconnect = 0;
    pad->wake_delay = 0;
    pad->report_interval = 1;
    pad->buttons = 0;
    pad->input_paused_for_update = 0;
    pad->alternate_peer = 0;
    pad->connect_delay = 0;
    pad->mode_hold = 0;
    pad->profile_dirty = 0;
    pad->connection_handle = 0;
    pad->charge_status = CHARGE_STATUS_NONE;
    pad->saved_options[0] = 0;
    pad->battery_level = 160;
    pad->profile_mask = 15;
    pad->indicator_mode = 0;
    pad->link_pending = 0;
    pad->link_state = 0;
    pad->usb_phase = 0;
    pad->report_mode = 0;
    pad->startup_option = 4;
    startup.runtime.startup_slot = 0;
    pad->indicator_period = 25;
    pad->service_requested = 1;
    pad->report_pending = 0;
    pad->report_delay = 0;
    pad->host_enabled = 1;

    Rumble *rumble = &pad->rumble;
    rumble->kick[MOTOR_LEFT] = 0;
    rumble->kick[MOTOR_RIGHT] = 0;
    rumble->timeout[MOTOR_LEFT] = 0;
    rumble->timeout[MOTOR_RIGHT] = 0;
    rumble->request[MOTOR_LEFT] = 0;
    rumble->request[MOTOR_RIGHT] = 0;
    pad->motor[MOTOR_LEFT].active = 0;
    pad->motor[MOTOR_RIGHT].active = 0;
    pad->rumble_override.active = 0;
    pad->rumble.profile = RUMBLE_DEFAULT;
}

static void restore_mode(SavedProfile profile)
{
    Controller *pad = controller_workspace();
    if (profile.signature == MODE_SIGNATURE) {
        pad->mode = profile.mode;
        pad->peer_option = profile.option;
        pad->alternate_peer = profile.alternate;
        if (profile.mode == MODE_BLUETOOTH) {
            COPY_PEER(&pad->peers[PEER_BLUETOOTH]);
        } else if (profile.mode == MODE_SWITCH) {
            COPY_PEER(&pad->peers[PEER_SWITCH]);
        } else if (profile.mode == MODE_FIXED_CLOCK) {
            if (profile.alternate) {
                COPY_PEER(&pad->peers[PEER_ALTERNATE]);
            } else {
                pad->peer_option = 0;
                COPY_PEER(&pad->peers[PEER_PRIMARY]);
            }
        }
    } else {
        pad->mode = MODE_SWITCH;
        pad->peer_option = 0;
        pad->alternate_peer = 0;
        COPY_PEER(&pad->peers[PEER_SWITCH]);
    }

    /* Read the mode back after selecting the peer. Switch leaves the
     * initial mask untouched. Unknown modes retain the last peer. */
    uint8_t mask = 15;
    switch (pad->mode) {
        case MODE_FIXED_CLOCK:
            if (!pad->alternate_peer)
                mask = 1;
            break;
        case MODE_SWITCH:
            return;
        case MODE_BLUETOOTH:
            mask = 3;
            break;
        case MODE_FLASHPLAY:
            break;
        default:
            pad->mode = MODE_SWITCH;
            break;
    }
    pad->profile_mask = mask;
}

static void restore_calibration(const uint8_t data[sizeof(StickRecord)])
{
    Controller *pad = controller_workspace();
    if (data[offsetof(StickRecord, signature)] == MODE_SIGNATURE) {
        for (unsigned i = 0; i < STICK_AXES; i++) {
            const uint8_t *center = data + offsetof(StickRecord, center) + 2 * i;
            pad->sticks.center[i] = center[0] | (center[1] << 8);
            const uint8_t *low = data + offsetof(StickRecord, low) + 2 * i;
            pad->sticks.low[i] = low[0] | (low[1] << 8);
            const uint8_t *high = data + offsetof(StickRecord, high) + 2 * i;
            pad->sticks.high[i] = high[0] | (high[1] << 8);
        }
        pad->sticks_calibrated = 1;
    } else {
        pad->sticks_calibrated = 0;
    }
}

static void dongle_restore(void)
{
    Controller *pad = controller_workspace();
    gamepad_sample();
    profiles_load_peers();
    pad->mode_flags = pad->buttons;
    switch_load_calibration();
    defaults();

    FlashplayProfile *flashplay = &pad->flashplay;
    records_read(RECORD_FLASHPLAY, flashplay, sizeof *flashplay);
    if (flashplay->signature != 0x55)
        memset(flashplay, 0, sizeof *flashplay);
    memcpy(pad->local_key, flashplay->local_key, sizeof pad->local_key);
    memcpy(pad->identity_key, flashplay->identity_key, sizeof pad->identity_key);

    /* Last peer, slot table and mode share the same input buffer. Short
     * reads leave the previous contents of the tail available to SI. */
    uint8_t calibration[sizeof(StickRecord)];
    uint8_t record[sizeof pad->peers];
    records_read(RECORD_LAST_PEER, record, sizeof(ClassicPeer));
    memcpy(pad->link_key, record, sizeof pad->link_key);
    memcpy(pad->peer_address, record + offsetof(ClassicPeer, address), sizeof pad->peer_address);
    records_read(RECORD_CLASSIC_PEERS, record, sizeof record);
    memcpy(&pad->peers[PEER_BLUETOOTH], record, sizeof(ClassicPeer));
    memcpy(&pad->peers[PEER_SWITCH], record + PEER_SWITCH * sizeof(ClassicPeer),
           sizeof(ClassicPeer));
    memcpy(&pad->peers[PEER_PRIMARY], record + PEER_PRIMARY * sizeof(ClassicPeer),
           sizeof(ClassicPeer));
    memcpy(&pad->peers[PEER_ALTERNATE], record + PEER_ALTERNATE * sizeof(ClassicPeer),
           sizeof(ClassicPeer));
    records_read(RECORD_PROFILE, record, sizeof(SavedProfile));
    restore_mode((SavedProfile){record[0], record[1], record[2], record[3]});
    records_load_settings();
    records_read(RECORD_STICK_CALIBRATION, calibration, sizeof calibration);
    restore_calibration(calibration);
    records_read(RECORD_INPUT_OPTIONS, pad->saved_options, sizeof pad->saved_options);
    pad->stick_warmup = 0;
    pad->indicator_mask = 1;
    channels_reset();
}

static int dongle_random(uint8_t *output, uint8_t length)
{
    random_fill_words(output, length);
    return 1;
}

static void start_mapping(void)
{
    Controller *pad = controller_workspace();
    pad->validate = mapping_validate;
    pad->random_bytes = dongle_random;
    mapping_validate(&startup.mapping);
    memset(&pad->mapping, 0, sizeof pad->mapping);
    for (unsigned i = 0; i < sizeof pad->tracks / sizeof *pad->tracks; ++i)
        memset(&pad->tracks[i], 0, sizeof pad->tracks[i]);
    pad->mapping.motion_enabled = 1;
    mapping_index();
    pad->mapping_mode = 0;
    memset(&pad->feedback, UNBOUND, sizeof pad->feedback);
}

int dongle_transition(Application *app, AppState state, const Intent *intent)
{
    Controller *pad = controller_workspace();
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
    pad->usb_port = 0;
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
