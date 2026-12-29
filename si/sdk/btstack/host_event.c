#include "include_lib/btstack/host_event.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btstack/classic_session.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "include_lib/btstack/host_init.h"
#include "sdk/btstack/host_state.h"
#include "sdk/btstack/le_bonding.h"
#include "sdk/btstack/le_session.h"
#include "sdk/btstack/signaling.h"
#include "kernel/message.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"
#include <stdbool.h>

/* The command carries sixteen octets of PIN whatever its length is. The
 * controller reads only the first four. */
enum { PIN_LENGTH = 4 };
static const uint8_t pin_code[16] = "0000";

/* Authentication is left out for a peer without a link key and for one of the
 * vendor's own devices, which have an address that begins with 55:AA. */
static bool skips_authentication(const HciConnectionComplete *event)
{
    enum { VENDOR_ADDRESS_0 = 0x55, VENDOR_ADDRESS_1 = 0xaa };
    return (peers_state()->link_key[0] == NO_LINK_KEY &&
            peers_state()->link_key[1] == NO_LINK_KEY) ||
           (event->address[4] == VENDOR_ADDRESS_1 && event->address[5] == VENDOR_ADDRESS_0);
}

static void open_hid_control(void)
{
    channels_restart(&classic_session.channels);
    classic_session.channel_service = PSM_HID_CONTROL;
    channels_connect(PSM_HID_CONTROL);
}

static void connection_complete(const HciConnectionComplete *event)
{
    enum { SWITCH_AND_SNIFF = LINK_POLICY_ROLE_SWITCH | LINK_POLICY_SNIFF };
    enum { RETRY_DELAY_TICKS = 10 };
    enum { EVERY_POLICY = SWITCH_AND_SNIFF | LINK_POLICY_HOLD | LINK_POLICY_PARK };
    connection_set_handle(event->link.handle[0]);
    if (event->link.status) {
        /* The user task acts on the action when the delay is over, so the
         * action goes first. */
        if (mode_state()->mode == MODE_SWITCH && link_flags_test(SWITCH_PAGE)) {
            bluetooth_disconnect();
            link_flags_set(RETRY_DISCONNECT);
            connection_set_retry_action(RETRY_PAGE);
            connection_set_retry_delay(RETRY_DELAY_TICKS);
        }
        return;
    }

    connection_set_retry_phase(0);
    if (mode_state()->request != OUTGOING_CONNECTION) {
        if (mode_state()->mode == MODE_BLUETOOTH) {
            hci_command(&hci_commands[CHANGE_PACKET_TYPE], connection_state()->handle,
                        HCI_DM1 | HCI_DH1 | HCI_NO_LONG_EDR);
            hci_command(&hci_commands[WRITE_LINK_POLICY], connection_state()->handle,
                        SWITCH_AND_SNIFF);
        }
        return;
    }

    task_delay(1);
    if (skips_authentication(event)) {
        open_hid_control();
        return;
    }
    task_delay(6);
    if (mode_state()->mode == MODE_BLUETOOTH) {
        hci_command(&hci_commands[WRITE_LINK_POLICY], connection_state()->handle, EVERY_POLICY);
        task_delay(2);
    }
    if (connection_state()->link_pending)
        hci_command(&hci_commands[REQUEST_AUTHENTICATION], connection_state()->handle);
}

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
        connection_set_hid_ready(0);
        connection_set_wireless_ready(0);
        /* Other tasks wait for these flags, so their order matters. */
        unsigned reason = event->reason;
        if (reason == HCI_REMOTE_USER_TERMINATED) {
            if (!link_flags_test(SWITCH_PAGE) && !link_flags_test(PEER_CONNECTING) &&
                !link_flags_test(USB_HOST))
                connection_set_wired_requested(1);
            connection_set_wireless_selected(0);
        } else {
            connection_set_wireless_selected(0);
            if (reason == HCI_REMOTE_POWER_OFF || reason == HCI_LOCAL_HOST_TERMINATED ||
                reason == HCI_CONNECTION_TIMEOUT) {
                connection_set_wired_requested(1);
            } else if (reason == HCI_LMP_RESPONSE_TIMEOUT) {
                connection_set_disconnect_pending(0);
                connection_set_wired_requested(1);
            }
        }
        if (link_flags_test(RETRY_DISCONNECT))
            connection_set_wired_requested(0);
    }
    host_resume_advertising(event);
}

/* The ticks between two reports for a sniff interval in slots. */
static uint8_t sniff_report_interval(uint16_t interval)
{
    if (interval <= 8)
        return 1;
    return interval <= 16 ? (interval < 16 ? 1 : 2) : (interval <= 24 ? 4 : 5);
}

static void mode_changed(const HciModeChange *event)
{
    enum { ACTIVE = 0, SNIFF = 2 };
    pacing_set_pending(1);
    pacing_set_delay(0);
    if (event->link.status != 0)
        return;
    if (event->mode == SNIFF) {
        report_flags_set(REPORT_SNIFF);
        if (mode_state()->mode == MODE_SWITCH) {
            uint16_t interval;
            bt_copy16(&interval, event->interval);
            pacing_set_interval(sniff_report_interval(interval));
        }
    } else if (event->mode == ACTIVE) {
        report_flags_clear(REPORT_SNIFF);
    }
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

static void encryption_changed(const HciLinkStatus *event)
{
    enum { SETTLE_TICKS = 10, RETRY_WAIT_TICKS = 40 };
    if (event->handle[0] != connection_state()->handle ||
        mode_state()->request != OUTGOING_CONNECTION)
        return;
    task_delay(SETTLE_TICKS);
    open_hid_control();
    if ((mode_state()->mode == MODE_SWITCH || mode_state()->mode == MODE_BLUETOOTH) &&
        mode_state()->flags & CONNECT_REQUEST) {
        mode_state_set_flags(mode_state()->flags & ~CONNECT_REQUEST);
        connection_set_retry_phase(RETRY_WAIT);
        connection_set_retry_ticks(RETRY_WAIT_TICKS);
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
    enum { ACL_LINK = 1, REMAIN_PERIPHERAL = 1 };
    enum { NO_INPUT_NO_OUTPUT = 3, NO_OUT_OF_BAND_DATA = 0, GENERAL_BONDING = 4 };
    const HciEventHeader *header = event;
    const uint8_t *peer = peers_state()->address;
    switch (header->code) {
        case HCI_EVENT_CONNECTION_COMPLETE:
            connection_complete(event);
            break;
        case HCI_EVENT_CONNECTION_REQUEST: {
            const HciConnectionRequest *request = event;
            if (request->type == ACL_LINK) {
                connection_set_connect_delay(0);
                peers_set_reversed_address(request->address);
                hci_command(&hci_commands[ACCEPT_CONNECTION], peer, REMAIN_PERIPHERAL);
            }
            break;
        }
        case HCI_EVENT_DISCONNECTION_COMPLETE:
            disconnected(event);
            break;
        case HCI_EVENT_AUTHENTICATION_COMPLETE: {
            const HciLinkStatus *authentication = event;
            if (authentication->status)
                hci_command(&hci_commands[LINK_KEY_NEGATIVE_REPLY], peer);
            else
                hci_command(&hci_commands[SET_CONNECTION_ENCRYPTION], connection_state()->handle,
                            1);
            break;
        }
        case HCI_EVENT_ENCRYPTION_CHANGE:
            encryption_changed(event);
            break;
        case HCI_EVENT_COMPLETED_PACKETS:
            completed_packets(event);
            break;
        case HCI_EVENT_MODE_CHANGE:
            mode_changed(event);
            break;
        case HCI_EVENT_PIN_REQUEST:
            hci_command(&hci_commands[PIN_CODE_REPLY], peer, PIN_LENGTH, pin_code);
            break;
        case HCI_EVENT_LINK_KEY_REQUEST: {
            const uint8_t *key = peers_state()->link_key;
            hci_command(&hci_commands[LINK_KEY_REPLY], peer, key);
            break;
        }
        case HCI_EVENT_LINK_KEY_NOTIFICATION: {
            const HciKeyNotification *notification = event;
            peers_set_link_key(notification->key);
            peers_set_dirty(1);
            break;
        }
        case HCI_EVENT_IO_CAPABILITY_REQUEST:
            hci_command(&hci_commands[IO_CAPABILITY_REPLY], peer, NO_INPUT_NO_OUTPUT,
                        NO_OUT_OF_BAND_DATA, GENERAL_BONDING);
            break;
        case HCI_EVENT_USER_CONFIRMATION_REQUEST:
            hci_command(&hci_commands[USER_CONFIRMATION_REPLY], peer);
            break;
        case HCI_EVENT_LE_META:
            le_event(event);
            break;
        default:
            break;
    }

    /* Any event advances the startup sequence while it is active. */
    if (host_state.driver->state == HOST_INITIALIZING) {
        host_state.driver->command++;
        host_initialize();
    }
}
