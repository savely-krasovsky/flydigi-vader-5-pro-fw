#include "bluetooth/host_init.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/host_advertising.h"
#include "bluetooth/host_state.h"
#include "bluetooth/inquiry_data.h"
#include "bluetooth/le_session.h"
#include "bluetooth/search.h"
#include "bluetooth/transport.h"
#include "kernel/message.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "link/board.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"

enum { COMPLETE_NAME = 9, INQUIRY_AND_PAGE_SCAN = 3 };

#define XBOX_NAME    "Xbox Wireless Controller"
#define SWITCH_NAME  "Pro Controller"
#define GAMEPAD_NAME "Gamepad"
#define BLANK_NAME   "       "

static const char xbox_name[] = XBOX_NAME;
static const char switch_name[] = SWITCH_NAME;
static const char gamepad_name[] = GAMEPAD_NAME;
static const char blank_name[] = BLANK_NAME;

static const DeviceResponse xbox_response = {.service_length = 5,
                                             .service_type = 3,
                                             .hid = {0x24, 0x11},
                                             .pnp = {0, 0x12},
                                             .name_length = 25,
                                             .name_type = COMPLETE_NAME,
                                             .name = XBOX_NAME,
                                             .id_length = 9,
                                             .id_type = 0x10,
                                             .source = {2},
                                             .vendor = {0x5e, 4},
                                             .product = {0xe0, 2},
                                             .version = {3, 9}};
static const NameResponse gamepad_response = {9, COMPLETE_NAME, GAMEPAD_NAME};
static const NameResponse blank_response = {9, COMPLETE_NAME, BLANK_NAME};
static const NameResponse switch_response = {16, COMPLETE_NAME, SWITCH_NAME};

const uint8_t host_advertisement[] = {
    2, 1,    5,                      /* Limited discovery, no BR/EDR */
    3, 0x19, 0xc2, 3,                /* HID mouse appearance */
    5, 0x12, 9,    0,    9,    0,    /* Preferred connection interval */
    5, 2,    0x12, 0x18, 0x0f, 0x18, /* HID and battery services */
    2, 0x0a, 0                       /* TX power */
};

const uint8_t fallback_name[] = {12,  COMPLETE_NAME, 'g', 'h', ' ', 'g', 'a',
                                 'm', 'e',           'p', 'a', 'd', ' '};

static void select_address(void)
{
    if (mode_state()->mode == MODE_FIXED_CLOCK)
        peers_set_local_profile(peers_state()->alternate ? 0xe0 : 0xe6);
    else if (mode_state()->mode == MODE_BLUETOOTH)
        peers_set_local_profile(0xe7);
    else
        peers_set_local_profile(0xe9);
    hci_set_address(peers_state()->local_address);
}

static void configure_scan(void)
{
    hci_command(&hci_commands[WRITE_INQUIRY_MODE], 2);
    task_delay(1);
    hci_command(&hci_commands[WRITE_DEFAULT_LINK_POLICY], 5);
    hci_command(&hci_commands[WRITE_PAGE_TIMEOUT], 0x5dc0);
    task_delay(1);
    hci_command(&hci_commands[WRITE_ACCEPT_TIMEOUT], 0xb540);
    hci_command(&hci_commands[WRITE_INQUIRY_SCAN_ACTIVITY], 4096, 18);
    hci_command(&hci_commands[WRITE_INQUIRY_SCAN_TYPE], 1);
    task_delay(1);
    hci_command(&hci_commands[WRITE_PAGE_SCAN_ACTIVITY], 512, 19);
    hci_command(&hci_commands[WRITE_PAGE_SCAN_TYPE], 1);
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
        /* Publish activation before the incoming link request. The
         * final startup step publishes it again after the handoff. */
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
        task_delay(10);
        link_flags_set(SWITCH_PAGE);
        link_flags_set(PEER_CONNECTING);
        uint8_t peer[6];
        read_page_address(peer);
        radio_random_page(peer, 1400);
        connection_set_retry_ticks(200);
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

static void write_local_name(void)
{
    switch (mode_state()->mode) {
        case MODE_SWITCH:
            hci_command(&hci_commands[WRITE_LOCAL_NAME], switch_name);
            break;
        case MODE_FIXED_CLOCK:
            if (peers_state()->alternate) {
                hci_command(&hci_commands[WRITE_LOCAL_NAME], blank_name);
            } else {
                hci_command(&hci_commands[WRITE_LOCAL_NAME], gamepad_name);
            }
            break;
        case MODE_BLUETOOTH:
            hci_command(&hci_commands[WRITE_LOCAL_NAME], xbox_name);
            break;
        default: /* Modes without a Classic identity use the Switch name. */
            hci_command(&hci_commands[WRITE_LOCAL_NAME], switch_name);
            break;
    }
}

static void write_device_class(void)
{
    if (mode_state()->mode == MODE_BLUETOOTH) {
        hci_command(&hci_commands[WRITE_DEVICE_CLASS], 0x0508);
    } else if (mode_state()->mode == MODE_FIXED_CLOCK) {
        hci_command(&hci_commands[WRITE_DEVICE_CLASS], 0x2504);
    } else {
        hci_command(&hci_commands[WRITE_DEVICE_CLASS], 0x2508);
    }
}

static void write_inquiry_response(void)
{
    if (mode_state()->mode == MODE_BLUETOOTH) {
        hci_command(&hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                    (const uint8_t *)&xbox_response);
    } else if (mode_state()->mode == MODE_FIXED_CLOCK) {
        if (peers_state()->alternate)
            hci_command(&hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                        (const uint8_t *)&blank_response);
        else
            hci_command(&hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                        (const uint8_t *)&gamepad_response);
    } else {
        hci_command(&hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                    (const uint8_t *)&switch_response);
    }
}

/* Even steps issue a command. An event advances the odd waiting step.
 * Advertising parameters and data are sent together on step 18. */
void host_initialize(void)
{
    uint8_t advertising_peer[6];
    switch (host_state.driver->command) {
        case 0:
            hci_command(&hci_commands[HCI_RESET]);
            host_state.control = 0;
            connection_set_interrupt_state(0);
            host_state.pending = 0;
            host_state.driver->command = 1;
            return;
        case 2:
            select_address();
            hci_command(&hci_commands[READ_BT_ADDRESS]);
            host_state.driver->command = 3;
            return;
        case 4:
            hci_command(&hci_commands[READ_BUFFER_SIZE]);
            host_state.driver->command = 5;
            return;
        case 6:
            hci_command(&hci_commands[READ_LOCAL_VERSION]);
            host_state.driver->command = 7;
            return;
        case 8:
            hci_command(&hci_commands[READ_LOCAL_NAME]);
            host_state.driver->command = 9;
            return;
        case 10:
            hci_command(&hci_commands[SET_EVENT_MASK], UINT32_MAX, 0x3fffffff);
            host_state.driver->command = 11;
            return;
        case 12:
            hci_command(&hci_commands[WRITE_SIMPLE_PAIRING_MODE], 1);
            host_state.driver->command = 13;
            return;
        case 14:
            hci_command(&hci_commands[LE_READ_BUFFER_SIZE]);
            host_state.driver->command = 15;
            return;
        case 16:
            hci_command(&hci_commands[LE_SET_EVENT_MASK], 0x1ff, 0);
            host_state.driver->command = 17;
            return;
        case 18:
            advertising_parameters(advertising_peer);
            host_state.driver->command = 19;
            /* fall through */
        case 20:
            advertising_data();
            host_state.driver->command = 21;
            return;
        case 22:
            scan_response();
            host_state.driver->command = 23;
            return;
        case 24:
            if (connection_state()->reconnect)
                hci_command(&hci_commands[LE_SET_ADV_ENABLE], 1);
            else
                hci_command(&hci_commands[LE_SET_ADV_ENABLE], 0);
            connection_set_reconnect(0);
            host_state.driver->command = 25;
            return;
        case 26:
            write_local_name();
            host_state.driver->command = 27;
            return;
        case 28:
            write_device_class();
            host_state.driver->command = 29;
            return;
        case 30:
            write_inquiry_response();
            host_state.driver->command = 31;
            return;
        case 32:
            if (!peers_state()->flashplay.connect)
                start_classic();
            connection_set_wired_requested(0);
            host_state.driver->command = HOST_FINISHED;
            host_state.driver->state = HOST_ACTIVE;
            return;
        default:
            return;
    }
}

/* After LE disconnect the host issues the same four commands without
 * waiting for individual responses. The event starts at the HCI code. */
void host_resume_advertising(const HciDisconnection *event)
{
    enum { CONNECTION_TIMEOUT = 8, ADVERTISING_FINALIZE = 4, ADVERTISING_FINISHED = 5 };
    uint8_t peer[6];

    if ((connection_state()->incoming == 1 || board_pairing() == PAIRING_INITIAL) &&
        event->reason == CONNECTION_TIMEOUT)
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
                /* The fifth step publishes completion without sending HCI. */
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
        /* The transport can change the current step during a command. */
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
