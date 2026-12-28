#include "link/mode.h"
#include "link/bluetooth.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "system/arithmetic.h"
#include "storage/records.h"
#include "link/pairing.h"
#include "system/message.h"
#include "system/task_config.h"
#include <stdbool.h>

void pairing_reset(void)
{
    p33_reset();
}

void select_wireless(Group group, PendingMode pending)
{
    controller.wireless_selected = 0;
    if (controller.pending_mode) {
        bool powered = controller.input_power;
        bool configured = !pi32_low_bit_clear(controller.link_state);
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
