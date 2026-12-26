#include "link/mode.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "storage/records.h"
#include "bluetooth/hci.h"
#include "system/message.h"
#include "system/task_config.h"

enum {
    REQUEST_FLASHPLAY = 1,
    REQUEST_WIRELESS = 17,
    EVENT_FLASHPLAY = 0x400004,
    EVENT_WIRELESS = 0x400007,
    BOOT_SERVICE = 2
};

/* Both update requests reach the same empty board callback in 3.6.0.5. */
void mode_update(UpdateMode mode)
{
    (void)mode;
}

void mode_pair(void)
{
    if (controller.disconnect_pending) {
        bluetooth_disconnect();
        task_delay(1);
    }
    records_save_mode(PENDING_PAIR);
    p33_reset();
}

static void select_wireless(Group group, PendingMode pending)
{
    controller.wireless_selected = 0;
    if (controller.pending_mode && (!controller.input_power || (controller.link_state & 1)))
        return;

    if (group == GROUP_FLASHPLAY) {
        controller.mode = MODE_FLASHPLAY;
        controller.flashplay_pair = 1;
        controller.flashplay_connect = 1;
        controller.mode_request = REQUEST_FLASHPLAY;
        controller.service_requested = 1;
        controller.pending_mode = PENDING_PAIR;
        task_post(bt_main_name, EVENT_FLASHPLAY, 0, NULL);
        return;
    }

    controller.mode = group == GROUP_SWITCH ? MODE_SWITCH : MODE_BLUETOOTH;
    controller.wireless_selected = 1;
    if (pending == PENDING_PAIR)
        mode_pair();
    else {
        controller.mode_flags |= CONNECT_REQUEST;
        controller.mode_request = REQUEST_WIRELESS;
        controller.service_requested = 1;
        controller.pending_mode = PENDING_CONNECT;
        task_post(bt_main_name, EVENT_WIRELESS, 0, NULL);
    }
}

void mode_select(Group group, Action action)
{
    switch (group) {
        case GROUP_SWITCH:
        case GROUP_BLUETOOTH:
        case GROUP_FLASHPLAY:
            if (action == ACTION_CONNECT || action == ACTION_PAIR)
                select_wireless(group, action == ACTION_CONNECT ? PENDING_CONNECT : PENDING_PAIR);
            break;
        case GROUP_SERVICE:
            if (controller.flags & USB_HOST) {
                nvram_set_boot_state(BOOT_SERVICE);
                p33_and(P3_ANA_LAT, 0xff);
                POWER_CONTROL |= RESET_CPU;
                for (;;) {
                }
            }
            break;
        case GROUP_WIRED:
            if (controller.input_power)
                controller.wired_requested = 1;
            break;
    }
}
