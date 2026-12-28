#include "link/mode.h"
#include "system/bluetooth_events.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "system/settings.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include <stdbool.h>

static void pairing_reset(void)
{
    p33_reset();
}

/* Both the standalone PAIR command and SELECT with a pairing action
 * let a pending disconnect settle for one tick before the reset. */
void mode_pair(void)
{
    if (controller.disconnect_pending) {
        bluetooth_disconnect();
        task_delay(1);
    }
    records_save_mode(PENDING_PAIR);
    pairing_reset();
}

void select_wireless(Group group, PendingMode pending)
{
    controller.wireless_selected = 0;
    if (controller.pending_mode) {
        bool powered = controller.input_power;
        bool configured = controller.link_state & 1;
        bool blocked = !powered || configured;
        if (blocked)
            return;
    }

    if (group == GROUP_SWITCH)
        controller.mode = MODE_SWITCH;
    else if (group == GROUP_BLUETOOTH)
        controller.mode = MODE_BLUETOOTH;
    else if (group == GROUP_FLASHPLAY) {
        controller.mode = MODE_FLASHPLAY;
        controller.flashplay.pair = 1;
        controller.flashplay.connect = 1;
        controller.mode_request = INCOMING_CONNECTION;
        controller.service_requested = 1;
        controller.pending_mode = PENDING_PAIR;
        task_post(bt_main_name, BT_PAIR, 0, NULL);
        return;
    } else
        return;

    controller.wireless_selected = 1;
    if (pending == PENDING_PAIR)
        mode_pair();
    else if (pending == PENDING_CONNECT) {
        controller.mode_flags |= CONNECT_REQUEST;
        controller.mode_request = OUTGOING_CONNECTION;
        controller.service_requested = 1;
        controller.pending_mode = PENDING_CONNECT;
        task_post(bt_main_name, BT_CONNECT, 0, NULL);
    }
}
