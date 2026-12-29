#include "apps/gamepad/bt/connect.h"
#include "apps/gamepad/link/board.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "include_lib/btctrler/search.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btstack/host_init.h"
#include "kernel/task.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/report_timing.h"
#include "apps/gamepad/state/peers.h"

enum { INQUIRY_AND_PAGE_SCAN = 3 };
enum { INQUIRY_WITH_EXTENDED_RESPONSE = 2, INTERLACED_SCAN = 1 };
/* 15 s and 29 s. */
enum { PAGE_TIMEOUT_SLOTS = 24000, ACCEPT_TIMEOUT_SLOTS = 46400 };
enum { INQUIRY_SCAN_INTERVAL_SLOTS = 4096, INQUIRY_SCAN_WINDOW_SLOTS = 18 };
enum { PAGE_SCAN_INTERVAL_SLOTS = 512, PAGE_SCAN_WINDOW_SLOTS = 19 };

unsigned bluetooth_connect(void)
{
    enum { ALLOW_ROLE_SWITCH = 1 };
    /* The page scan repetition mode is R0 or R1. A clock offset counts only with
     * its top bit set. */
    enum { SCAN_R0 = 0, SCAN_R1 = 1, OFFSET_VALID = 0x8000, OFFSET = 0x6433 };
    enum {
        ALL_BASIC = HCI_DM1 | HCI_DH1 | HCI_DM3 | HCI_DH3 | HCI_DM5 | HCI_DH5,
        SHORT_BASIC_OR_EDR = HCI_DM1 | HCI_DH1 | HCI_NO_LONG_EDR,
        SHORT_BASIC_ONLY = HCI_NO_2_DH1 | HCI_NO_3_DH1 | HCI_NO_LONG_EDR
    };
    const uint8_t *peer = peers_state()->address;
    link_flags_clear(PEER_CONNECTING);
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            return hci_command(&create_connection, peer, ALL_BASIC, SCAN_R1, 0,
                               OFFSET_VALID | OFFSET, ALLOW_ROLE_SWITCH);
        case MODE_BLUETOOTH:
            return hci_command(&create_connection, peer, SHORT_BASIC_OR_EDR, SCAN_R0, 0, 0,
                               ALLOW_ROLE_SWITCH);
        default:
            return hci_command(&create_connection, peer, SHORT_BASIC_ONLY, SCAN_R0, 0, 0,
                               ALLOW_ROLE_SWITCH);
    }
}

static void configure_scan(void)
{
    hci_command(&hci_commands[WRITE_INQUIRY_MODE], INQUIRY_WITH_EXTENDED_RESPONSE);
    task_delay(1);
    hci_command(&hci_commands[WRITE_DEFAULT_LINK_POLICY],
                LINK_POLICY_ROLE_SWITCH | LINK_POLICY_SNIFF);
    hci_command(&hci_commands[WRITE_PAGE_TIMEOUT], PAGE_TIMEOUT_SLOTS);
    task_delay(1);
    hci_command(&hci_commands[WRITE_ACCEPT_TIMEOUT], ACCEPT_TIMEOUT_SLOTS);
    hci_command(&hci_commands[WRITE_INQUIRY_SCAN_ACTIVITY], INQUIRY_SCAN_INTERVAL_SLOTS,
                INQUIRY_SCAN_WINDOW_SLOTS);
    hci_command(&hci_commands[WRITE_INQUIRY_SCAN_TYPE], INTERLACED_SCAN);
    task_delay(1);
    hci_command(&hci_commands[WRITE_PAGE_SCAN_ACTIVITY], PAGE_SCAN_INTERVAL_SLOTS,
                PAGE_SCAN_WINDOW_SLOTS);
    hci_command(&hci_commands[WRITE_PAGE_SCAN_TYPE], INTERLACED_SCAN);
    task_delay(1);
    hci_command(&hci_commands[WRITE_INQUIRY_TX_POWER], 0);
    task_delay(1);
}

static void start_classic(void)
{
    if (connection_state()->incoming == 1) {
        policy_set_wireless_selected(1);
        if (mode_state()->mode == MODE_BLUETOOTH)
            configure_scan();
        hci_command(&hci_commands[WRITE_SCAN_ENABLE], INQUIRY_AND_PAGE_SCAN);
        host_activate();
        mode_state_set_request(INCOMING_CONNECTION);
        return;
    }

    hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
    mode_state_set_request(OUTGOING_CONNECTION);
    if (!(mode_state()->flags & CONNECT_REQUEST)) {
        link_flags_clear(SWITCH_PAGE);
        if (connection_policy()->connect_enabled)
            bluetooth_connect();
    } else if (mode_state()->mode == MODE_SWITCH) {
        enum { SETTLE_TICKS = 10, PAGE_MS = 1400, RETRY_TICKS = 200 };
        task_delay(SETTLE_TICKS);
        link_flags_set(SWITCH_PAGE);
        link_flags_set(PEER_CONNECTING);
        uint8_t peer[BT_ADDRESS_BYTES];
        read_page_address(peer);
        radio_random_page(peer, PAGE_MS);
        policy_set_retry_ticks(RETRY_TICKS);
        policy_set_retry_phase(RETRY_PAGE);
    } else {
        mode_state_set_flags(mode_state()->flags & ~CONNECT_REQUEST);
        if (connection_policy()->connect_enabled) {
            bluetooth_connect();
            policy_set_retry_phase(RETRY_CONNECT);
            policy_set_retry_ticks(0);
        }
    }
}

void host_configured(void)
{
    if (!peers_state()->flashplay.connect)
        start_classic();
    policy_set_wired_requested(0);
}

void host_restart(void)
{
    connection_set_incoming(0);
    report_set_interval(1);
    policy_set_wireless_ready(0);
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
    connection_set_reconnect(1);
    link_flags_clear(PEER_LINKED);
    policy_set_connect_enabled(0);
    policy_set_connect_delay(0);
    policy_set_wireless_selected(0);
    policy_set_link_pending(0);
    policy_set_reconnect_time(0);
    mode_state_set_pending(RECONNECT_MODE);
    host_start();
}

void host_resume_advertising(const HciDisconnection *event)
{
    if ((connection_state()->incoming == 1 || board_pairing() == PAIRING_INITIAL) &&
        event->reason == HCI_CONNECTION_TIMEOUT)
        policy_set_wired_requested(0);
    uint16_t handle = event->link.handle[0] | event->link.handle[1] << 8;
    if (handle != connection_state()->le_handle.value)
        return;
    policy_set_wired_requested(0);
    host_advertise();
}
