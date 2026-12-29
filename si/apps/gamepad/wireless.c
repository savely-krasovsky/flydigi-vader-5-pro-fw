#include "apps/gamepad/task_state.h"
#include "btstack/hci.h"
#include "driver/charger_detect.h"
#include "driver/p33.h"
#include "kernel/message.h"
#include "apps/gamepad/link/mode.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "apps/gamepad/state/cable.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/peers.h"
#include "apps/gamepad/settings/settings.h"
#include "system/os/os_api.h"
#include <stdbool.h>

static void pairing_reset(void)
{
    p33_reset();
}

/* Both the standalone PAIR command and SELECT with a pairing action
 * let a pending disconnect settle for one tick before the reset. */
void mode_pair(void)
{
    if (connection_state()->disconnect_pending) {
        bluetooth_disconnect();
        os_time_dly(1);
    }
    records_save_mode(PENDING_PAIR);
    pairing_reset();
}

void select_wireless(Group group, PendingMode pending)
{
    policy_set_wireless_selected(0);
    if (mode_state()->pending) {
        bool powered = charger_input_present();
        bool configured = cable_state()->linked & 1;
        bool blocked = !powered || configured;
        if (blocked)
            return;
    }

    if (group == GROUP_SWITCH)
        mode_state_set_mode(MODE_SWITCH);
    else if (group == GROUP_BLUETOOTH)
        mode_state_set_mode(MODE_BLUETOOTH);
    else if (group == GROUP_FLASHPLAY) {
        mode_state_set_mode(MODE_FLASHPLAY);
        flashplay_profile()->pair = 1;
        flashplay_profile()->connect = LE_CONNECT_PAIR;
        mode_state_set_request(INCOMING_CONNECTION);
        task_state.service_requested = 1;
        mode_state_set_pending(PENDING_PAIR);
        task_post(bt_main_name, BT_PAIR, 0, NULL);
        return;
    } else
        return;

    policy_set_wireless_selected(1);
    if (pending == PENDING_PAIR)
        mode_pair();
    else if (pending == PENDING_CONNECT) {
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
        mode_state_set_request(OUTGOING_CONNECTION);
        task_state.service_requested = 1;
        mode_state_set_pending(PENDING_CONNECT);
        task_post(bt_main_name, BT_CONNECT, 0, NULL);
    }
}
