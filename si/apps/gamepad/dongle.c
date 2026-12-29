#include "apps/gamepad/app_charge.h"
#include "apps/gamepad/include/app_action.h"
#include "apps/gamepad/board/br23/io.h"
#include "apps/gamepad/bt/task.h"
#include "apps/gamepad/task_state.h"
#include "apps/gamepad/user.h"
#include "apps/gamepad/user_cfg.h"
#include "btstack/channels.h"
#include "btctrler/controller_task.h"
#include "btstack/host.h"
#include "apps/gamepad/bt/serial.h"
#include "driver/clock.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/p33.h"
#include "driver/random.h"
#include "apps/gamepad/feedback/rumble.h"
#include "apps/gamepad/input/gamepad.h"
#include "kernel/task_config.h"
#include "apps/gamepad/link/bus.h"
#include "apps/gamepad/profile/frame.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/switch/session.h"
#include "system/app_core.h"
#include "apps/gamepad/power/battery.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "apps/gamepad/state/cable.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/lighting/indicator.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"
#include "apps/gamepad/settings/settings.h"
#include "apps/gamepad/usb/device.h"
#include "apps/gamepad/usb/hid.h"
#include "system/os/os_api.h"

/* The value before the first sample of the battery. */
enum { INITIAL_BATTERY = 160 };
enum { STARTUP_OPTION = 4 };
enum { SYSTEM_HZ = 96000000, USB_EVENT_PRIORITY = 2 };

static void dongle_identify(void)
{
    peers_set_local_address(bluetooth_address());
    serial_identify();
    le_identify(bluetooth_address());
    board_usb_inputs(false);
}

static void defaults(void)
{
    link_flags_write(0);
    report_flags_write(0);
    mode_state_set_mode(MODE_SWITCH);
    task_state.mode_delay = 0;
    connection_set_peer(0);
    connection_set_reconnect(0);
    policy_set_wake_delay(0);
    report_set_interval(1);
    gamepad_clear_buttons();
    report_set_paused(0);
    peers_set_alternate(0);
    policy_set_connect_delay(0);
    mode_state_set_hold(0);
    peers_set_dirty(0);
    connection_set_handle(0);
    battery_set_charge_status(CHARGE_STATUS_NONE);
    battery_set_level(INITIAL_BATTERY);
    indicator_set_profile_mask(LIGHT_ALL);
    indicator_set_mode(INDICATOR_RUNNING);
    policy_set_link_pending(0);
    cable_set_linked(0);
    cable_set_phase(CABLE_CONFIGURED);
    switch_set_report_mode(0);
    settings_set_startup_option(STARTUP_OPTION);
    settings_set_startup_slot(0);
    task_state.indicator_period = CONNECT_INTERVAL;
    task_state.service_requested = 1;
    report_set_pending(0);
    report_set_delay(0);
    host_reset();
    rumble_reset();
}

static void restore_peer(const SavedProfile *profile)
{
    mode_state_set_mode(profile->mode);
    peers_set_option(profile->option);
    peers_set_alternate(profile->alternate);
    if (profile->mode == MODE_BLUETOOTH) {
        peers_select(&peers_state()->classic[PEER_BLUETOOTH]);
    } else if (profile->mode == MODE_SWITCH) {
        peers_select(&peers_state()->classic[PEER_SWITCH]);
    } else if (profile->mode == MODE_FIXED_CLOCK) {
        if (profile->alternate) {
            peers_select(&peers_state()->classic[PEER_ALTERNATE]);
        } else {
            peers_set_option(0);
            peers_select(&peers_state()->classic[PEER_PRIMARY]);
        }
    }
}

static void restore_mode(SavedProfile profile)
{
    if (profile.signature == MODE_SIGNATURE) {
        restore_peer(&profile);
    } else {
        mode_state_set_mode(MODE_SWITCH);
        peers_set_option(0);
        peers_set_alternate(0);
        peers_select(&peers_state()->classic[PEER_SWITCH]);
    }

    /* Read the mode back after selecting the peer. Switch leaves the
     * initial mask untouched. Unknown modes retain the last peer. */
    uint8_t mask = LIGHT_ALL;
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            if (!peers_state()->alternate)
                mask = LIGHT_FIRST;
            break;
        case MODE_SWITCH:
            return;
        case MODE_BLUETOOTH:
            mask = LIGHT_FIRST_TWO;
            break;
        case MODE_FLASHPLAY:
            break;
        default:
            mode_state_set_mode(MODE_SWITCH);
            break;
    }
    indicator_set_profile_mask(mask);
}

static void dongle_restore(void)
{
    gamepad_sample();
    profiles_load_peers();
    mode_state_set_flags(gamepad_state()->buttons);
    switch_load_calibration();
    defaults();

    flashplay_load();
    le_set_local_key(flashplay_profile()->local_key);

    /* Last peer, slot table and mode share the same input buffer. Short
     * reads leave the previous contents of the tail available to SI. */
    SavedProfile profile;
    peers_load(&profile);
    restore_mode(profile);
    records_load_settings();
    stick_load_calibration();
    features_load();
    indicator_set_mask(LIGHT_FIRST);
    channels_reset();
}

static int dongle_random(uint8_t *output, uint8_t length)
{
    random_fill_words(output, length);
    return 1;
}

static int dongle_transition(struct application *app, enum app_state state, struct intent *intent)
{
    (void)app;
    if (state != APP_STA_START || !intent || intent->action != ACTION_DONGLE)
        return 0;

    clock_set("sys", SYSTEM_HZ);
    radio_set_clock(clk_get("sys"));
    p33_or(P3_ANA_CON2, VCM_DETECT);
    board_io_start();
    dongle_identify();
    dongle_restore();
    os_time_dly(1);

    event_register(USB_EVENT_PRIORITY, usb_device_dispatch);
    usb_events_reset();
    controller_launch();
    while (!controller_wait_ready())
        os_time_dly(2);

    bus_start();
    mapping_start(dongle_random);
    flashplay_reset();
    gamepad_sample();
    task_launch(user_task, user_name);
    os_taskq_post_type(user_name, USER_START, 0, NULL);
    task_launch(host_task, stack_name);
    task_launch(bluetooth_task, bt_main_name);
    os_taskq_post_type(bt_main_name, BT_START, 0, NULL);
    return 0;
}

static int dongle_event(struct application *app, struct sys_event *event)
{
    (void)app;
    if (event->type == EVENT_DEVICE && event->source == SOURCE_CHARGER)
        app_charge_event(event->device.code);
    return 0;
}

const char dongle_name[] = "dongle";
static const struct application_operation dongle_ops = {
    .state_machine = dongle_transition,
    .event_handler = dongle_event,
};

REGISTER_APPLICATION(dongle_app) = {
    .state = APP_STA_DESTROY,
    .action = ACTION_DONGLE,
    .name = dongle_name,
    .ops = &dongle_ops,
};
