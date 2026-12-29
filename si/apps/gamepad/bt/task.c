#include "apps/gamepad/bt/task.h"
#include "apps/gamepad/bt/connect.h"
#include "apps/gamepad/bt/cable.h"
#include "apps/gamepad/bt/link.h"
#include "apps/gamepad/bt/report.h"
#include "apps/gamepad/bt/start.h"
#include "apps/gamepad/bt/state.h"
#include "apps/gamepad/task_state.h"
#include "apps/gamepad/user.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/search.h"
#include "apps/gamepad/include/buttons.h"
#include "driver/charger_detect.h"
#include "driver/shutdown.h"
#include "apps/gamepad/feedback/rumble.h"
#include "kernel/message.h"
#include "apps/gamepad/include/records.h"
#include "apps/gamepad/link/mode.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/switch/session.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/lighting/indicator.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"
#include "apps/gamepad/settings/rumble_profile.h"
#include "apps/gamepad/settings/settings.h"
#include <stdbool.h>

BluetoothWork bluetooth_work;

/* Bits of link_flags(). */
enum { ALTERNATE_WAKE = 1u << 22, WAKE_CHANGED = 1u << 24 };

/* ConnectionPolicy.wake_delay counts the ticks of the power-off. */
enum {
    WAKE_DELAY_RELEASED = 81, /* the wait with Home up */
    WAKE_DELAY_HELD = 1000,   /* the wait with Home down */
    WAKE_DELAY_PAST = 0xff00  /* past both waits */
};

enum { PAGE_TIME_MS = 1400, PAGE_RETRY_TICKS = 200 };
/* Ticks from the connection to the request for sniff mode, and the values
 * of that request in slots of 625 us. */
enum { SNIFF_DELAY = 100, SNIFF_MAX = 12, SNIFF_MIN = 6, SNIFF_ATTEMPT = 2, SNIFF_TIMEOUT = 0 };
/* Reports before the light of the first player comes on. */
enum { SWITCH_STARTUP = 100 };

static void flashplay_tick(void)
{
    task_delay(1);
    profiles_save();
    if (connection_state()->peer) {
        link_flags_set(PEER_LINKED);
    } else {
        link_flags_clear(PEER_LINKED);
        if (peers_count_delay())
            connection_set_peer(1);
    }
    if (connection_policy()->wired_requested) {
        if (charger_input_present()) {
            mode_reset();
        } else {
            if (connection_state()->peer) {
                connection_set_peer(0);
                connection_set_control_ready(0);
                /* The ABI passes an aggregate through a pointer to its outgoing
                 * copy. The HCI handle field therefore carries the low half
                 * of a stack address, including for a valid LE handle. */
                hci_command(&hci_commands[DISCONNECT], connection_state()->le_handle,
                            HCI_REMOTE_USER_TERMINATED);
            }
            mode_state_set_pending(WAKE_MODE);
            policy_set_wake_delay(WAKE_DELAY_PAST);
            link_post(BT_POWER_OFF);
        }
    }
    if (mode_state()->pending == RECONNECT_MODE)
        link_post(BT_FLASHPLAY);
}

static void disconnect(void)
{
    if (connection_state()->disconnect_pending) {
        connection_set_disconnect_pending(0);
        connection_set_hid_ready(0);
        policy_set_wireless_ready(0);
        bluetooth_disconnect();
    }
}

static bool power_off_waits(void)
{
    if (!board_home_released())
        return connection_policy()->wake_delay < WAKE_DELAY_HELD;
    if (link_flags_test(WAKE_CHANGED)) {
        link_flags_clear(WAKE_CHANGED);
        mode_reset();
    }
    if (link_flags_test(CABLE_PRESENT))
        mode_reset();
    return connection_policy()->wake_delay < WAKE_DELAY_RELEASED;
}

static void power_off_tick(void)
{
    link_flags_clear(PEER_LINKED);
    mode_state_set_pending(WAKE_MODE);
    profiles_save();
    disconnect();
    policy_set_wake_delay(connection_policy()->wake_delay + 1);
    task_delay(1);
    if (!power_off_waits()) {
        shutdown_signal();
        task_delay(1);
        shutdown_power_off();
    }
    link_queue_power_off();
}

static void delayed_connect(void)
{
    if (connection_policy()->wireless_ready) {
        policy_set_connect_delay(0);
        return;
    }
    if (!policy_count_connect())
        return;
    policy_set_wireless_selected(0);
    connection_set_incoming(0);
    hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
    mode_state_set_request(OUTGOING_CONNECTION);
    if (!(mode_state()->flags & CONNECT_REQUEST)) {
        link_flags_clear(SWITCH_PAGE);
    } else if (mode_state()->mode == MODE_SWITCH) {
        link_flags_set(SWITCH_PAGE);
        link_flags_set(PEER_CONNECTING);
        uint8_t peer[6];
        read_page_address(peer);
        radio_random_page(peer, PAGE_TIME_MS);
        policy_set_retry_ticks(PAGE_RETRY_TICKS);
        policy_set_retry_phase(RETRY_PAGE);
        return;
    } else {
        mode_state_set_flags(mode_state()->flags & ~CONNECT_REQUEST);
    }
    bluetooth_connect();
}

static void save_wake(void)
{
    /* The writer populates only the five fields used at startup. The
     * remaining record bytes retain their previous stack contents. */
    uint8_t settings[sizeof(SettingsRecord)];
    settings[offsetof(SettingsRecord, signature)] = SETTINGS_SIGNATURE;
    settings[offsetof(SettingsRecord, option)] = settings_state()->startup_option;
    settings[offsetof(SettingsRecord, slot)] = settings_startup_slot();
    settings[offsetof(SettingsRecord, rumble)] = rumble_profile();
    settings[offsetof(SettingsRecord, wake)] = settings_state()->wake_variant;
    records_write(RECORD_SETTINGS, settings, sizeof settings);
}

static void hid_connected(void)
{
    connection_set_disconnect_pending(1);
    task_state.service_time = 0;
    switch_set_usb(0);
    if (settings_state()->wake_variant == WAKE_ALTERNATE) {
        settings_set_wake_variant(WAKE_STANDARD);
        link_flags_set(WAKE_CHANGED);
        link_flags_clear(ALTERNATE_WAKE);
        save_wake();
    }
    switch (mode_state()->mode) {
        case MODE_SWITCH:
            switch_set_report_id(SWITCH_SIMPLE);
            switch_set_startup(SWITCH_STARTUP);
            break;
        case MODE_FIXED_CLOCK:
            link_flags_set(PEER_LINKED);
            indicator_set_profile_mask(LIGHT_FIRST);
            break;
        case MODE_BLUETOOTH:
            link_flags_set(PEER_LINKED);
            indicator_set_profile_mask(LIGHT_FIRST_TWO);
            break;
        default:
            break;
    }
    if (mode_state()->request != OUTGOING_CONNECTION)
        report_set_delay(0);
    else if (!report_timing()->pending)
        report_set_delay(SNIFF_DELAY);
}

static void update_hid(void)
{
    uint8_t online = connection_state()->hid_ready;
    uint8_t pending = connection_state()->disconnect_pending;
    if (!online) {
        if (pending & 1) {
            mode_state_set_request(OUTGOING_CONNECTION);
            rumble_set_motor(MOTOR_LEFT, 0);
            rumble_set_motor(MOTOR_RIGHT, 0);
        }
        connection_set_disconnect_pending(0);
    } else if (!(pending & 1)) {
        hid_connected();
    } else if (report_count_delay() && !report_timing()->pending) {
        hci_command(&hci_commands[SNIFF_MODE], connection_state()->handle, SNIFF_MAX, SNIFF_MIN,
                    SNIFF_ATTEMPT, SNIFF_TIMEOUT);
    }
}

static void classic_tick(void)
{
    delayed_connect();
    report_delay();
    cable_check();
    if (connection_policy()->wireless_ready) {
        update_hid();
        profiles_save();
        if (connection_state()->hid_ready)
            report_send();
    }
    if (connection_policy()->wired_requested) {
        disconnect();
        if (charger_input_present()) {
            mode_reset();
        } else {
            policy_set_wake_delay(0);
            link_queue_power_off();
        }
    }
    if (mode_state()->pending == RECONNECT_MODE)
        link_post(BT_CLASSIC);
}

void bluetooth_task(void)
{
    /* Eight mailbox words precede the paging and settings buffers. */
    enum { BT_MESSAGE_WORDS = 8 };
    uint32_t message[BT_MESSAGE_WORDS];
    for (;;) {
        if (task_wait(message) != MESSAGE_RECEIVED)
            continue;
        switch (message[0]) {
            case BT_START:
                bluetooth_start();
                break;
            case BT_CABLE:
                cable_tick();
                break;
            case BT_MODE_CHANGE:
                mode_state_set_pending(BT_MODE_CHANGE);
                break;
            case BT_PAIR:
                link_pair();
                break;
            case BT_CONNECT:
                link_reconnect();
                break;
            case BT_CLASSIC:
                classic_tick();
                break;
            case BT_POWER_OFF:
                power_off_tick();
                break;
            case BT_FLASHPLAY:
                flashplay_tick();
                break;
            default:
                /* BT_LE_CONNECTED only wakes the task. The host has already
                 * set wireless_ready and peer before posting it. */
                break;
        }
    }
}
