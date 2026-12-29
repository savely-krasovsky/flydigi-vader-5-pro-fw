#include "include_lib/btstack/host_init.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btstack/host_advertising.h"
#include "sdk/btstack/host_state.h"
#include "sdk/btstack/le_session.h"
#include "include_lib/btstack/product.h"
#include "include_lib/btctrler/search.h"
#include "kernel/message.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"

enum { INQUIRY_AND_PAGE_SCAN = 3 };
enum { INQUIRY_WITH_EXTENDED_RESPONSE = 2, INTERLACED_SCAN = 1 };
/* 15 s and 29 s. */
enum { PAGE_TIMEOUT_SLOTS = 24000, ACCEPT_TIMEOUT_SLOTS = 46400 };
enum { INQUIRY_SCAN_INTERVAL_SLOTS = 4096, INQUIRY_SCAN_WINDOW_SLOTS = 18 };
enum { PAGE_SCAN_INTERVAL_SLOTS = 512, PAGE_SCAN_WINDOW_SLOTS = 19 };

/* The events the controller reports, one bit each: all that the
 * specification defines. */
#define EVENT_MASK_LOW  UINT32_MAX
#define EVENT_MASK_HIGH 0x3fffffff
#define LE_EVENT_MASK   0x1ff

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
        connection_set_wireless_selected(1);
        if (mode_state()->mode == MODE_BLUETOOTH)
            configure_scan();
        hci_command(&hci_commands[WRITE_SCAN_ENABLE], INQUIRY_AND_PAGE_SCAN);
        /* The host is active before another task can see the request. */
        volatile HciHost *host = host_state.driver;
        host->command = HOST_FINISHED;
        host->state = HOST_ACTIVE;
        mode_state_set_request(INCOMING_CONNECTION);
        return;
    }

    hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
    mode_state_set_request(OUTGOING_CONNECTION);
    if (!(mode_state()->flags & CONNECT_REQUEST)) {
        link_flags_clear(SWITCH_PAGE);
        if (connection_state()->connect_enabled)
            bluetooth_connect();
    } else if (mode_state()->mode == MODE_SWITCH) {
        enum { SETTLE_TICKS = 10, PAGE_MS = 1400, RETRY_TICKS = 200 };
        task_delay(SETTLE_TICKS);
        link_flags_set(SWITCH_PAGE);
        link_flags_set(PEER_CONNECTING);
        uint8_t peer[BT_ADDRESS_BYTES];
        read_page_address(peer);
        radio_random_page(peer, PAGE_MS);
        connection_set_retry_ticks(RETRY_TICKS);
        connection_set_retry_phase(RETRY_PAGE);
    } else {
        mode_state_set_flags(mode_state()->flags & ~CONNECT_REQUEST);
        if (connection_state()->connect_enabled) {
            bluetooth_connect();
            connection_set_retry_phase(RETRY_CONNECT);
            connection_set_retry_ticks(0);
        }
    }
}

/* An even step sends a command. The event that answers it advances the odd
 * step after it, in which the host waits. */
enum StartupStep {
    STEP_RESET = 0,
    STEP_ADDRESS = 2,
    STEP_BUFFER_SIZE = 4,
    STEP_VERSION = 6,
    STEP_READ_NAME = 8,
    STEP_EVENT_MASK = 10,
    STEP_SIMPLE_PAIRING = 12,
    STEP_LE_BUFFER_SIZE = 14,
    STEP_LE_EVENT_MASK = 16,
    STEP_ADV_PARAMETERS = 18,
    STEP_ADV_DATA = 20,
    STEP_SCAN_RESPONSE = 22,
    STEP_ADV_ENABLE = 24,
    STEP_WRITE_NAME = 26,
    STEP_DEVICE_CLASS = 28,
    STEP_INQUIRY_RESPONSE = 30,
    STEP_START = 32
};

/* The even steps up to and including STEP_INQUIRY_RESPONSE. */
static void startup_command(unsigned step)
{
    uint8_t advertising_peer[BT_ADDRESS_BYTES];
    switch (step) {
        case STEP_RESET:
            hci_command(&hci_commands[HCI_RESET]);
            host_state.control = 0;
            connection_set_interrupt_state(0);
            host_state.pending = 0;
            break;
        case STEP_ADDRESS:
            peers_set_local_profile(classic_address_octet());
            hci_set_address(peers_state()->local_address);
            hci_command(&hci_commands[READ_BT_ADDRESS]);
            break;
        case STEP_BUFFER_SIZE:
            hci_command(&hci_commands[READ_BUFFER_SIZE]);
            break;
        case STEP_VERSION:
            hci_command(&hci_commands[READ_LOCAL_VERSION]);
            break;
        case STEP_READ_NAME:
            hci_command(&hci_commands[READ_LOCAL_NAME]);
            break;
        case STEP_EVENT_MASK:
            hci_command(&hci_commands[SET_EVENT_MASK], EVENT_MASK_LOW, EVENT_MASK_HIGH);
            break;
        case STEP_SIMPLE_PAIRING:
            hci_command(&hci_commands[WRITE_SIMPLE_PAIRING_MODE], 1);
            break;
        case STEP_LE_BUFFER_SIZE:
            hci_command(&hci_commands[LE_READ_BUFFER_SIZE]);
            break;
        case STEP_LE_EVENT_MASK:
            hci_command(&hci_commands[LE_SET_EVENT_MASK], LE_EVENT_MASK, 0);
            break;
        case STEP_ADV_PARAMETERS:
            advertising_parameters(advertising_peer);
            break;
        case STEP_ADV_DATA:
            advertising_data();
            break;
        case STEP_SCAN_RESPONSE:
            scan_response();
            break;
        case STEP_ADV_ENABLE:
            hci_command(&hci_commands[LE_SET_ADV_ENABLE], connection_state()->reconnect ? 1 : 0);
            connection_set_reconnect(0);
            break;
        case STEP_WRITE_NAME:
            hci_command(&hci_commands[WRITE_LOCAL_NAME], classic_local_name());
            break;
        case STEP_DEVICE_CLASS:
            hci_command(&hci_commands[WRITE_DEVICE_CLASS], classic_device_class());
            break;
        case STEP_INQUIRY_RESPONSE:
            hci_command(&hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                        classic_inquiry_response());
            break;
        default:
            break;
    }
}

void host_initialize(void)
{
    unsigned step = host_state.driver->command;
    if (step == STEP_START) {
        if (!peers_state()->flashplay.connect)
            start_classic();
        connection_set_wired_requested(0);
        host_state.driver->command = HOST_FINISHED;
        host_state.driver->state = HOST_ACTIVE;
        return;
    }
    if (step > STEP_START || step % 2)
        return;
    startup_command(step);
    host_state.driver->command = step + 1;
    /* The data goes out at once, without an event in between. */
    if (step == STEP_ADV_PARAMETERS) {
        startup_command(STEP_ADV_DATA);
        host_state.driver->command = STEP_ADV_DATA + 1;
    }
}

/* After the end of an LE link the commands go out one after the other, without
 * a wait for their events. */
void host_resume_advertising(const HciDisconnection *event)
{
    enum { ADVERTISING_FINALIZE = 4, ADVERTISING_FINISHED = 5 };
    uint8_t peer[BT_ADDRESS_BYTES];

    if ((connection_state()->incoming == 1 || board_pairing() == PAIRING_INITIAL) &&
        event->reason == HCI_CONNECTION_TIMEOUT)
        connection_set_wired_requested(0);
    uint16_t handle = event->link.handle[0] | event->link.handle[1] << 8;
    if (handle != connection_state()->le_handle.value)
        return;
    connection_set_wired_requested(0);

    uint8_t step = le_session.advertising_step;
    while (step < ADVERTISING_FINISHED) {
        switch (step) {
            case ADVERTISING_FINALIZE:
            default:
                le_session.advertising_step = step + 1;
                step = ADVERTISING_FINISHED;
                continue;
            case 0:
                advertising_parameters(peer);
                break;
            case 1:
                advertising_data();
                break;
            case 2:
                scan_response();
                break;
            case 3:
                hci_command(&hci_commands[LE_SET_ADV_ENABLE], 1);
                connection_set_reconnect(0);
                break;
        }
        /* A disconnection during the command starts the sequence again. */
        step = ++le_session.advertising_step;
    }
}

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
