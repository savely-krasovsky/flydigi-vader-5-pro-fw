#include "link/mode.h"
#include "link/bluetooth.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include "bluetooth/hci.h"
#include "system/message.h"
#include "system/task_config.h"

/* Both update requests reach the same empty board callback in 3.6.0.5. */
void mode_update(UpdateMode mode)
{
    (void)mode;
}

void pairing_reset(void)
{
    p33_reset();
}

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
    if (controller.pending_mode && (!controller.input_power || (controller.link_state & 1)))
        return;

    switch (group) {
        case GROUP_SWITCH:
            controller.mode = MODE_SWITCH;
            break;
        case GROUP_BLUETOOTH:
            controller.mode = MODE_BLUETOOTH;
            break;
        case GROUP_FLASHPLAY:
            controller.mode = MODE_FLASHPLAY;
            controller.flashplay.pair = 1;
            controller.flashplay.connect = 1;
            controller.mode_request = INCOMING_CONNECTION;
            controller.service_requested = 1;
            controller.pending_mode = PENDING_PAIR;
            task_post(bt_main_name, BT_PAIR, 0, NULL);
            return;
        default:
            return;
    }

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
