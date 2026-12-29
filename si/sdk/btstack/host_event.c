#include "include_lib/btstack/host_event.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "include_lib/btstack/host_init.h"
#include "sdk/btstack/host_state.h"
#include "sdk/btstack/le_bonding.h"
#include "sdk/btstack/le_session.h"
#include "kernel/message.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/pacing.h"
#include "system/peers.h"

static void disconnected(const HciDisconnection *event)
{
    uint16_t handle;
    bt_copy16(&handle, event->link.handle);
    if (handle == connection_state()->le_handle.value) {
        connection_set_interrupt_state(0);
        host_state.control = 0;
        le_session.subscribed = 0;
        connection_set_peer(0);
        le_session.advertising_step = 0;
    } else {
        classic_event(event);
    }
    host_resume_advertising(event);
}

static void completed_packets(const HciCompletedPackets *event)
{
    unsigned handle = event->handle[0] | event->handle[1] << 8;
    if (handle == connection_state()->le_handle.value) {
        if (pacing_state()->le_outstanding)
            pacing_set_le_outstanding(pacing_state()->le_outstanding - event->count[0]);
    } else if (handle == connection_state()->handle) {
        pacing_set_completed(pacing_state()->completed + 1);
        if (pacing_state()->outstanding)
            pacing_set_outstanding(pacing_state()->outstanding - 1);
    }
}

static void le_connected(const HciLeConnection *event)
{
    le_session.peer_address_type = event->address_type;
    peers_set_reversed_address(event->address);
    le_bonding_select();
    connection_set_le_handle((LeHandle){bt_load16(event->link.handle) & HANDLE_MASK});
    task_delay(1);
    if (peers_state()->flashplay.connect == LE_CONNECT_KNOWN) {
        connection_set_wireless_ready(1);
        connection_set_peer(1);
        task_post(bt_main_name, BT_LE_CONNECTED, 0, NULL);
    }
    host_state.driver->state = HOST_ACTIVE;
}

static void le_event(const void *event)
{
    const HciLeMeta *meta = event;
    switch (meta->subevent) {
        case LE_META_CONNECTION_COMPLETE:
            le_connected(event);
            break;
        case LE_META_CONNECTION_UPDATE: {
            const HciLeStatus *update = event;
            le_hold_connection(bt_load16(update->handle));
            break;
        }
        case LE_META_KEY_REQUEST: {
            const uint8_t *key = le_session.local_key;
            host_state.driver->state = HOST_ACTIVE;
            hci_command(&hci_commands[LE_LONG_TERM_KEY_REPLY], connection_state()->le_handle.value,
                        key);
            if (peers_state()->flashplay.connect == LE_CONNECT_PAIR)
                le_bonding_distribute();
            break;
        }
        default:
            break;
    }
}

void host_event(const void *event)
{
    const HciEventHeader *header = event;
    switch (header->code) {
        case HCI_EVENT_DISCONNECTION_COMPLETE:
            disconnected(event);
            break;
        case HCI_EVENT_COMPLETED_PACKETS:
            completed_packets(event);
            break;
        case HCI_EVENT_LE_META:
            le_event(event);
            break;
        default:
            classic_event(event);
            break;
    }

    /* Any event advances the startup sequence while it is active. */
    if (host_state.driver->state == HOST_INITIALIZING) {
        host_state.driver->command++;
        host_initialize();
    }
}
