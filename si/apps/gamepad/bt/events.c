#include "include_lib/btstack/host_event.h"
#include "apps/gamepad/bt/connect.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "include_lib/btstack/channels.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btstack/hci.h"
#include "kernel/task.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"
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
            policy_set_retry_action(RETRY_PAGE);
            policy_set_retry_delay(RETRY_DELAY_TICKS);
        }
        return;
    }

    policy_set_retry_phase(0);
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
        channels_open_hid();
        return;
    }
    task_delay(6);
    if (mode_state()->mode == MODE_BLUETOOTH) {
        hci_command(&hci_commands[WRITE_LINK_POLICY], connection_state()->handle, EVERY_POLICY);
        task_delay(2);
    }
    if (connection_policy()->link_pending)
        hci_command(&hci_commands[REQUEST_AUTHENTICATION], connection_state()->handle);
}

static void disconnected(const HciDisconnection *event)
{
    connection_set_hid_ready(0);
    policy_set_wireless_ready(0);
    /* Other tasks wait for these flags, so their order matters. */
    unsigned reason = event->reason;
    if (reason == HCI_REMOTE_USER_TERMINATED) {
        if (!link_flags_test(SWITCH_PAGE) && !link_flags_test(PEER_CONNECTING) &&
            !link_flags_test(USB_HOST))
            policy_set_wired_requested(1);
        policy_set_wireless_selected(0);
    } else {
        policy_set_wireless_selected(0);
        if (reason == HCI_REMOTE_POWER_OFF || reason == HCI_LOCAL_HOST_TERMINATED ||
            reason == HCI_CONNECTION_TIMEOUT) {
            policy_set_wired_requested(1);
        } else if (reason == HCI_LMP_RESPONSE_TIMEOUT) {
            connection_set_disconnect_pending(0);
            policy_set_wired_requested(1);
        }
    }
    if (link_flags_test(RETRY_DISCONNECT))
        policy_set_wired_requested(0);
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
    report_set_pending(1);
    report_set_delay(0);
    if (event->link.status != 0)
        return;
    if (event->mode == SNIFF) {
        report_flags_set(REPORT_SNIFF);
        if (mode_state()->mode == MODE_SWITCH) {
            uint16_t interval;
            bt_copy16(&interval, event->interval);
            report_set_interval(sniff_report_interval(interval));
        }
    } else if (event->mode == ACTIVE) {
        report_flags_clear(REPORT_SNIFF);
    }
}

static void encryption_changed(const HciLinkStatus *event)
{
    enum { SETTLE_TICKS = 10, RETRY_WAIT_TICKS = 40 };
    if (event->handle[0] != connection_state()->handle ||
        mode_state()->request != OUTGOING_CONNECTION)
        return;
    task_delay(SETTLE_TICKS);
    channels_open_hid();
    if ((mode_state()->mode == MODE_SWITCH || mode_state()->mode == MODE_BLUETOOTH) &&
        mode_state()->flags & CONNECT_REQUEST) {
        mode_state_set_flags(mode_state()->flags & ~CONNECT_REQUEST);
        policy_set_retry_phase(RETRY_WAIT);
        policy_set_retry_ticks(RETRY_WAIT_TICKS);
    }
}

void classic_event(const void *event)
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
                policy_set_connect_delay(0);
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
        default:
            break;
    }
}
