#include "bluetooth/host_init.h"
#include "system/bluetooth_events.h"
#include "reconstruction/ram.h"
#include "kernel/message.h"
#include "kernel/task_config.h"

void host_start(void)
{
    task_post(stack_name, HOST_START, 0, NULL);
}

void host_restart(void)
{
    controller.incoming_link = 0;
    controller.report_interval = 1;
    controller.wireless_ready = 0;
    controller.hid_ready = 0;
    controller.disconnect_pending = 0;
    controller.reconnect = 1;
    controller.flags &= ~PEER_LINKED;
    controller.connect_enabled = 0;
    controller.connect_delay = 0;
    controller.wireless_selected = 0;
    controller.link_pending = 0;
    controller.reconnect_time = 0;
    controller.pending_mode = RECONNECT_MODE;
    host_start();
}
