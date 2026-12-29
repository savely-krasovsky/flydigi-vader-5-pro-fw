#include "include_lib/btstack/host.h"
#include "apps/gamepad/bt/connect.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/hid_input.h"
#include "kernel/message.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "apps/gamepad/state/cable.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/peers.h"
#include <string.h>

/* Transactions of the HID control channel, with their type in the high nibble. */
enum { HID_GET_INPUT_REPORT = 0x41, HID_VIRTUAL_CABLE_UNPLUG = 0x15, HID_DATA = 0xa0 };
enum { HANDSHAKE_SUCCESS = 0, HANDSHAKE_INVALID_REPORT_ID = 2, BATTERY_REPORT = 4 };

void hid_control_request(uint8_t transaction, uint8_t report)
{
    if (transaction == HID_VIRTUAL_CABLE_UNPLUG) {
        policy_set_wired_requested(1);
    } else if ((transaction & HID_DATA) != HID_DATA) {
        if (transaction == HID_GET_INPUT_REPORT && report == BATTERY_REPORT &&
            mode_state()->mode == MODE_BLUETOOTH)
            hid_handshake(HANDSHAKE_INVALID_REPORT_ID);
        else
            hid_handshake(HANDSHAKE_SUCCESS);
    }
}

void classic_channel_response(uint8_t result)
{
    enum { REFUSED_RETRY_TICKS = 5 };
    if (result) {
        policy_set_retry_phase(RETRY_WAIT);
        policy_set_retry_ticks(REFUSED_RETRY_TICKS);
        return;
    }
    link_flags_clear(PEER_CONNECTING);
}

void classic_hid_ready(void)
{
    if (connection_state()->incoming == 1 && !(peers_state()->dirty & 1)) {
        peers_set_dirty(1);
        uint8_t unknown[sizeof peers_state()->link_key];
        memset(unknown, NO_LINK_KEY, sizeof unknown);
        peers_set_link_key(unknown);
    }
    connection_set_control_ready(2);
    policy_set_wireless_ready(1);
    connection_set_hid_ready(1);
    connection_set_incoming(0);
    policy_set_retry_phase(0);
    policy_set_retry_ticks(0);
    /* The USB interrupt can change ownership between these two checks. */
    if (link_flags_test(VENDOR_SESSION) && link_flags_test(USB_HOST)) {
        link_flags_clear(USB_HOST);
        bluetooth_release_usb();
    }
}

/* The host has closed the HID control channel, and with it the connection. */
void classic_control_closed(void)
{
    enum { RETRY_DELAY_TICKS = 10 };
    bluetooth_disconnect();
    uint8_t linked = cable_state()->linked;
    uint32_t flags = link_flags();
    if (linked) {
        if (flags & USB_HOST) {
            mode_state_set_pending(IDLE_MODE);
            task_post(bt_main_name, BT_CABLE, 0, NULL);
        }
        return;
    }
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
    policy_set_wireless_ready(0);
    if (flags & SWITCH_PAGE) {
        link_flags_set(RETRY_DISCONNECT);
        policy_set_retry_action(RETRY_CONNECT);
        policy_set_retry_delay(RETRY_DELAY_TICKS);
    } else {
        policy_set_wired_requested(1);
    }
}
