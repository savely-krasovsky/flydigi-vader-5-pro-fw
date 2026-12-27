#include "bluetooth/host_init.h"
#include "bluetooth/host_advertising.h"
#include "bluetooth/inquiry_data.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/random_page.h"
#include "link/bluetooth.h"
#include "link/peer.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/task.h"

enum { COMPLETE_NAME = 9, INQUIRY_AND_PAGE_SCAN = 3 };

#define XBOX_NAME    "Xbox Wireless Controller"
#define SWITCH_NAME  "Pro Controller"
#define GAMEPAD_NAME "Gamepad"
#define BLANK_NAME   "       "

const char xbox_name[] = XBOX_NAME;
const char switch_name[] = SWITCH_NAME;
const char gamepad_name[] = GAMEPAD_NAME;
const char blank_name[] = BLANK_NAME;

const DeviceResponse xbox_response = {.service_length = 5,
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
const NameResponse gamepad_response = {9, COMPLETE_NAME, GAMEPAD_NAME};
const NameResponse blank_response = {9, COMPLETE_NAME, BLANK_NAME};
const NameResponse switch_response = {16, COMPLETE_NAME, SWITCH_NAME};

const uint8_t host_advertisement[] = {
    2, 1,    5,                      /* Limited discovery, no BR/EDR */
    3, 0x19, 0xc2, 3,                /* HID mouse appearance */
    5, 0x12, 9,    0,    9,    0,    /* Preferred connection interval */
    5, 2,    0x12, 0x18, 0x0f, 0x18, /* HID and battery services */
    2, 0x0a, 0                       /* TX power */
};

const uint8_t fallback_name[] = {12,  COMPLETE_NAME, 'g', 'h', ' ', 'g', 'a',
                                 'm', 'e',           'p', 'a', 'd', ' '};

_Static_assert(sizeof xbox_name == sizeof catalog.xbox_name &&
                   sizeof switch_name == sizeof catalog.switch_name &&
                   sizeof gamepad_name == sizeof catalog.gamepad_name &&
                   sizeof blank_name == sizeof catalog.blank_name,
               "HCI local name fields");
_Static_assert(sizeof host_advertisement == sizeof catalog.host_advertisement &&
                   sizeof fallback_name == sizeof catalog.fallback_name,
               "LE advertising fields");

static void select_address(void)
{
    uint8_t *address = controller.local_address;
    if (controller.mode == MODE_FIXED_CLOCK) {
        address[3] = controller.alternate_peer ? 0xe0 : 0xe6;
        hci_set_address(address);
    } else if (controller.mode == MODE_BLUETOOTH) {
        address[3] = 0xe7;
        hci_set_address(address);
    } else {
        address[3] = 0xe9;
        hci_set_address(address);
    }
}

static void configure_scan(void)
{
    hci_command(&catalog.hci_commands[WRITE_INQUIRY_MODE], 2);
    task_delay(1);
    hci_command(&catalog.hci_commands[WRITE_DEFAULT_LINK_POLICY], 5);
    hci_command(&catalog.hci_commands[WRITE_PAGE_TIMEOUT], 0x5dc0);
    task_delay(1);
    hci_command(&catalog.hci_commands[WRITE_ACCEPT_TIMEOUT], 0xb540);
    hci_command(&catalog.hci_commands[WRITE_INQUIRY_SCAN_ACTIVITY], 4096, 18);
    hci_command(&catalog.hci_commands[WRITE_INQUIRY_SCAN_TYPE], 1);
    task_delay(1);
    hci_command(&catalog.hci_commands[WRITE_PAGE_SCAN_ACTIVITY], 512, 19);
    hci_command(&catalog.hci_commands[WRITE_PAGE_SCAN_TYPE], 1);
    task_delay(1);
    hci_command(&catalog.hci_commands[WRITE_INQUIRY_TX_POWER], 0);
    task_delay(1);
}

static void start_classic(void)
{
    if (controller.incoming_link == 1) {
        controller.wireless_selected = 1;
        if (controller.mode == MODE_BLUETOOTH)
            configure_scan();
        hci_command(&catalog.hci_commands[WRITE_SCAN_ENABLE], INQUIRY_AND_PAGE_SCAN);
        /* Publish activation before the incoming link request. The
         * final startup step publishes it again after the handoff. */
        volatile HciHost *host = controller.host;
        host->command = HOST_FINISHED;
        host->state = HOST_ACTIVE;
        controller.mode_request = INCOMING_CONNECTION;
        return;
    }

    hci_command(&catalog.hci_commands[WRITE_SCAN_ENABLE], 0);
    controller.mode_request = OUTGOING_CONNECTION;
    if (!(controller.mode_flags & CONNECT_REQUEST)) {
        controller.flags &= ~SWITCH_PAGE;
        if (controller.connect_enabled)
            bluetooth_connect();
    } else if (controller.mode == MODE_SWITCH) {
        task_delay(10);
        volatile uint32_t *flags = &controller.flags;
        *flags |= SWITCH_PAGE;
        *flags |= PEER_CONNECTING;
        uint8_t peer[6];
        read_page_address(peer);
        radio_random_page(peer, 1400);
        controller.retry_ticks = 200;
        controller.retry_phase = RETRY_PAGE;
    } else {
        controller.mode_flags &= ~CONNECT_REQUEST;
        if (controller.connect_enabled) {
            bluetooth_connect();
            controller.retry_phase = RETRY_CONNECT;
            controller.retry_ticks = 0;
        }
    }
}

static void write_local_name(void)
{
    switch (controller.mode) {
        case MODE_SWITCH:
            hci_command(&catalog.hci_commands[WRITE_LOCAL_NAME], catalog.switch_name);
            break;
        case MODE_FIXED_CLOCK:
            if (controller.alternate_peer) {
                hci_command(&catalog.hci_commands[WRITE_LOCAL_NAME], catalog.blank_name);
            } else {
                hci_command(&catalog.hci_commands[WRITE_LOCAL_NAME], catalog.gamepad_name);
            }
            break;
        case MODE_BLUETOOTH:
            hci_command(&catalog.hci_commands[WRITE_LOCAL_NAME], catalog.xbox_name);
            break;
        default: /* Modes without a Classic identity use the Switch name. */
            hci_command(&catalog.hci_commands[WRITE_LOCAL_NAME], catalog.switch_name);
            break;
    }
}

static void write_device_class(void)
{
    if (controller.mode == MODE_BLUETOOTH) {
        hci_command(&catalog.hci_commands[WRITE_DEVICE_CLASS], 0x0508);
    } else if (controller.mode == MODE_FIXED_CLOCK) {
        hci_command(&catalog.hci_commands[WRITE_DEVICE_CLASS], 0x2504);
    } else {
        hci_command(&catalog.hci_commands[WRITE_DEVICE_CLASS], 0x2508);
    }
}

static void write_inquiry_response(void)
{
    if (controller.mode == MODE_BLUETOOTH) {
        hci_command(&catalog.hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                    (const uint8_t *)&catalog.reports.xbox_response);
    } else if (controller.mode == MODE_FIXED_CLOCK) {
        if (controller.alternate_peer)
            hci_command(&catalog.hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                        (const uint8_t *)&catalog.reports.blank_response);
        else
            hci_command(&catalog.hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                        (const uint8_t *)&catalog.reports.gamepad_response);
    } else {
        hci_command(&catalog.hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1,
                    (const uint8_t *)&catalog.reports.switch_response);
    }
}

/* Even steps issue a command. An event advances the odd waiting step.
 * Advertising parameters and data are sent together on step 18. */
void host_initialize(void)
{
    uint8_t advertising_peer[6];
    switch (controller.host->command) {
        case 0:
            hci_command(&catalog.hci_commands[HCI_RESET]);
            controller.control_state = 0;
            controller.interrupt_state = 0;
            controller.host_pending = 0;
            controller.host->command = 1;
            return;
        case 2:
            select_address();
            hci_command(&catalog.hci_commands[READ_BT_ADDRESS]);
            controller.host->command = 3;
            return;
        case 4:
            hci_command(&catalog.hci_commands[READ_BUFFER_SIZE]);
            controller.host->command = 5;
            return;
        case 6:
            hci_command(&catalog.hci_commands[READ_LOCAL_VERSION]);
            controller.host->command = 7;
            return;
        case 8:
            hci_command(&catalog.hci_commands[READ_LOCAL_NAME]);
            controller.host->command = 9;
            return;
        case 10:
            hci_command(&catalog.hci_commands[SET_EVENT_MASK], UINT32_MAX, 0x3fffffff);
            controller.host->command = 11;
            return;
        case 12:
            hci_command(&catalog.hci_commands[WRITE_SIMPLE_PAIRING_MODE], 1);
            controller.host->command = 13;
            return;
        case 14:
            hci_command(&catalog.hci_commands[LE_READ_BUFFER_SIZE]);
            controller.host->command = 15;
            return;
        case 16:
            hci_command(&catalog.hci_commands[LE_SET_EVENT_MASK], 0x1ff, 0);
            controller.host->command = 17;
            return;
        case 18:
            advertising_parameters(advertising_peer);
            controller.host->command = 19;
            /* fall through */
        case 20:
            advertising_data();
            controller.host->command = 21;
            return;
        case 22:
            scan_response();
            controller.host->command = 23;
            return;
        case 24:
            if (controller.reconnect)
                hci_command(&catalog.hci_commands[LE_SET_ADV_ENABLE], 1);
            else
                hci_command(&catalog.hci_commands[LE_SET_ADV_ENABLE], 0);
            controller.reconnect = 0;
            controller.host->command = 25;
            return;
        case 26:
            write_local_name();
            controller.host->command = 27;
            return;
        case 28:
            write_device_class();
            controller.host->command = 29;
            return;
        case 30:
            write_inquiry_response();
            controller.host->command = 31;
            return;
        case 32:
            if (!controller.flashplay.connect)
                start_classic();
            controller.wired_requested = 0;
            controller.host->command = HOST_FINISHED;
            controller.host->state = HOST_ACTIVE;
            return;
        default:
            return;
    }
}
