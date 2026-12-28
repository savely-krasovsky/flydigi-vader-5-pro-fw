#include "bluetooth/host_init.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/pacing.h"

void host_start(void)
{
    task_post(stack_name, HOST_START, 0, NULL);
}

void host_restart(void)
{
    connection_set_incoming(0);
    pacing_set_interval(1);
    connection_set_wireless_ready(0);
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
    connection_set_reconnect(1);
    link_flags_clear(PEER_LINKED);
    connection_set_connect_enabled(0);
    connection_set_connect_delay(0);
    connection_set_wireless_selected(0);
    connection_set_link_pending(0);
    connection_set_reconnect_time(0);
    mode_state_set_pending(RECONNECT_MODE);
    host_start();
}
