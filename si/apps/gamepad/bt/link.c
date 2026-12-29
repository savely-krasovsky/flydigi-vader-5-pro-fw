#include "apps/gamepad/bt/link.h"
#include "apps/gamepad/bt/connect.h"
#include "apps/gamepad/bt/task.h"
#include "apps/gamepad/task_state.h"
#include "btstack/host_init.h"
#include "kernel/message.h"
#include "apps/gamepad/link/board.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"
#include "system/os/os_api.h"

enum {
    PAIRING_REQUESTED = 2, /* board_pairing() */
    PAIR_INTERVAL = 8,
    PAIR_TICKS = 250,
    PAIR_DEBOUNCE_TICKS = 3,
    RECONNECT_DELAY = 200
};

void link_post(BluetoothEvent event)
{
    task_post(bt_main_name, event, 0, NULL);
}

void link_request(bool pair)
{
    mode_state_set_request(pair ? INCOMING_CONNECTION : OUTGOING_CONNECTION);
    task_state.indicator_period = pair ? PAIR_INTERVAL : CONNECT_INTERVAL;
    task_state.service_requested = 1;
}

void link_queue_power_off(void)
{
    mode_state_set_pending(WAKE_MODE);
    link_post(BT_POWER_OFF);
}

bool link_pairing_held(void)
{
    if (++task_state.mode_delay == 1)
        os_time_dly(PAIR_DEBOUNCE_TICKS);
    return task_state.mode_delay >= PAIR_TICKS;
}

static void schedule_classic(void)
{
    task_state.service_requested = 1;
    mode_state_set_pending(RECONNECT_MODE);
    report_set_interval(1);
    link_post(BT_CLASSIC);
}

static uint8_t select_peer(void)
{
    uint8_t mode = mode_state()->mode;
    board_set_pairing(PAIRING_INITIAL);
    if (mode == MODE_BLUETOOTH) {
        peers_select(&peers_state()->classic[PEER_BLUETOOTH]);
    } else if (mode == MODE_SWITCH) {
        peers_select(&peers_state()->classic[PEER_SWITCH]);
    } else if (mode == MODE_FIXED_CLOCK) {
        if (peers_state()->alternate) {
            peers_select(&peers_state()->classic[PEER_ALTERNATE]);
        } else {
            peers_set_option(0);
            peers_select(&peers_state()->classic[PEER_PRIMARY]);
        }
    } else {
        return mode;
    }
    /* The selected transport may change while ROM copies the peer. */
    return mode_state()->mode;
}

typedef struct {
    bool enabled, incoming;
    uint16_t delay;
    uint8_t request;
} ReconnectPolicy;

static ReconnectPolicy reconnect_policy(uint8_t mode)
{
    ReconnectPolicy result;
    switch (mode) {
        case MODE_SWITCH:
        case MODE_BLUETOOTH:
            result.enabled = true;
            result.incoming = false;
            result.delay = 0;
            result.request = OUTGOING_CONNECTION;
            break;
        case MODE_FIXED_CLOCK: {
            uint8_t peer = peers_state()->alternate;
            result.request = peer ? OUTGOING_CONNECTION : INCOMING_CONNECTION;
            result.incoming = !peer;
            result.delay = peer ? 0 : RECONNECT_DELAY;
            result.enabled = peer != 0;
            break;
        }
        default:
            result.enabled = false;
            result.incoming = true;
            result.delay = RECONNECT_DELAY;
            result.request = INCOMING_CONNECTION;
            break;
    }
    return result;
}

static void clear_peer(void)
{
    connection_set_peer(0);
    connection_set_control_ready(0);
}

static void restart_flashplay(void)
{
    host_restart();
    link_post(BT_FLASHPLAY);
}

static void prepare_classic(bool incoming)
{
    connection_set_incoming(incoming);
    report_set_interval(1);
    policy_set_wireless_ready(0);
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
}

static void start_classic(bool pair)
{
    link_flags_clear(PEER_LINKED);
    host_start();
    if (pair)
        policy_set_wireless_selected(1);
    policy_set_link_pending(1);
    policy_set_reconnect_time(0);
    if (pair)
        mode_state_set_request(INCOMING_CONNECTION);
    task_state.indicator_period = pair ? PAIR_INTERVAL : CONNECT_INTERVAL;
    schedule_classic();
}

/* Pairing samples the transport after closing the previous control
 * channel. Reconnection has already selected a peer at that point. */
void link_pair(void)
{
    clear_peer();
    uint8_t mode = mode_state()->mode;
    board_set_pairing(PAIRING_REQUESTED);
    if (mode == MODE_FLASHPLAY) {
        restart_flashplay();
        return;
    }
    flashplay_profile()->connect = 0;
    prepare_classic(true);
    start_classic(true);
}

void link_reconnect(void)
{
    uint8_t mode = select_peer();
    clear_peer();
    if (mode == MODE_FLASHPLAY) {
        restart_flashplay();
        return;
    }
    prepare_classic(false);
    flashplay_profile()->connect = 0;
    ReconnectPolicy policy = reconnect_policy(mode);
    policy_set_connect_enabled(policy.enabled);
    policy_set_connect_delay(policy.delay);
    policy_set_wireless_selected(policy.incoming);
    connection_set_incoming(policy.incoming);
    mode_state_set_request(policy.request);
    start_classic(false);
}
