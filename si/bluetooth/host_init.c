#include "bluetooth/host_init.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/random_page.h"
#include "link/board.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"
#include "system/task.h"
#include <string.h>

enum {
    COMPLETE_NAME = 9,
    EXTENDED_RESPONSE_SIZE = 256,
    ADV_INTERVAL = 160,
    ALL_CHANNELS = 7,
    INQUIRY_AND_PAGE_SCAN = 3
};

#define XBOX_NAME    "Xbox Wireless Controller"
#define SWITCH_NAME  "Pro Controller"
#define GAMEPAD_NAME "Gamepad"
#define BLANK_NAME   "       "

static const char xbox_name[] = XBOX_NAME;
static const char switch_name[] = SWITCH_NAME;
static const char gamepad_name[] = GAMEPAD_NAME;
static const char blank_name[] = BLANK_NAME;

typedef struct {
    uint8_t length, type;
    char name[EXTENDED_RESPONSE_SIZE - 2];
} NameResponse;

typedef struct {
    uint8_t service_length, service_type, hid[2], pnp[2];
    uint8_t name_length, name_type;
    char name[24];
    uint8_t id_length, id_type, source[2], vendor[2], product[2], version[2];
    uint8_t reserved[214];
} DeviceResponse;

_Static_assert(sizeof(NameResponse) == EXTENDED_RESPONSE_SIZE &&
                   sizeof(DeviceResponse) == EXTENDED_RESPONSE_SIZE,
               "extended inquiry data");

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

static const uint8_t host_advertisement[] = {
    2, 1,    5,                      /* Limited discovery, no BR/EDR */
    3, 0x19, 0xc2, 3,                /* HID mouse appearance */
    5, 0x12, 9,    0,    9,    0,    /* Preferred connection interval */
    5, 2,    0x12, 0x18, 0x0f, 0x18, /* HID and battery services */
    2, 0x0a, 0                       /* TX power */
};

static const uint8_t fallback_name[] = {12,  COMPLETE_NAME, 'g', 'h', ' ', 'g', 'a',
                                        'm', 'e',           'p', 'a', 'd', ' '};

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

static void select_address(void)
{
    uint8_t *address = controller.local_address;
    if (controller.mode == MODE_BLUETOOTH)
        address[3] = 0xe7;
    else if (controller.mode == MODE_FIXED_CLOCK)
        address[3] = controller.alternate_peer ? 0xe0 : 0xe6;
    else
        address[3] = 0xe9;
    hci_set_address(address);
}

static const char *local_name(void)
{
    if (controller.mode == MODE_BLUETOOTH)
        return xbox_name;
    if (controller.mode == MODE_FIXED_CLOCK)
        return controller.alternate_peer ? blank_name : gamepad_name;
    return switch_name;
}

static const uint8_t *inquiry_response(void)
{
    if (controller.mode == MODE_BLUETOOTH)
        return (const uint8_t *)&xbox_response;
    if (controller.mode == MODE_FIXED_CLOCK)
        return (const uint8_t *)(controller.alternate_peer ? &blank_response : &gamepad_response);
    return (const uint8_t *)&switch_response;
}

static unsigned device_class(void)
{
    if (controller.mode == MODE_FIXED_CLOCK)
        return 0x2504;
    if (controller.mode == MODE_BLUETOOTH)
        return 0x0508;
    return 0x2508;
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
    if (controller.incoming_link == 1) {
        controller.wireless_selected = 1;
        if (controller.mode == MODE_BLUETOOTH)
            configure_scan();
        hci_command(&hci_commands[WRITE_SCAN_ENABLE], INQUIRY_AND_PAGE_SCAN);
        controller.mode_request = INCOMING_CONNECTION;
        return;
    }

    hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
    controller.mode_request = OUTGOING_CONNECTION;
    if (!(controller.mode_flags & CONNECT_REQUEST)) {
        controller.flags &= ~SWITCH_PAGE;
        if (controller.connect_enabled)
            bluetooth_connect();
    } else if (controller.mode == MODE_SWITCH) {
        task_delay(10);
        controller.flags |= SWITCH_PAGE | PEER_CONNECTING;
        uint8_t peer[6];
        bt_reverse(controller.peer_address, peer, sizeof peer);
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

static void advertising_parameters(void)
{
    uint8_t peer[6] = {0};
    hci_command(&hci_commands[LE_SET_ADV_PARAMETERS], ADV_INTERVAL, ADV_INTERVAL, 0, 0, 0, peer,
                ALL_CHANNELS, 0);
}

static void advertising_data(void)
{
    hci_command(&hci_commands[LE_SET_ADV_DATA], sizeof host_advertisement,
                sizeof host_advertisement, host_advertisement);
}

static void scan_response(void)
{
    if (!controller.name_size) {
        controller.name_size = sizeof fallback_name;
        memcpy(&controller.advertisement, fallback_name, sizeof fallback_name);
    }
    hci_command(&hci_commands[LE_SET_SCAN_RESPONSE], controller.name_size, controller.name_size,
                (const uint8_t *)&controller.advertisement);
}

/* After LE disconnect the host issues the same four commands without
 * waiting for individual responses. The event starts at the HCI code. */
void host_resume_advertising(const uint8_t *event)
{
    enum { CONNECTION_TIMEOUT = 8, ADVERTISING_FINISHED = 5 };
    if ((controller.incoming_link == 1 || board.pairing == PAIRING_INITIAL) &&
        event[5] == CONNECTION_TIMEOUT)
        controller.wired_requested = 0;
    if (bt_read16(event, 3) != controller.le_handle)
        return;
    controller.wired_requested = 0;
    while (controller.advertising_step < ADVERTISING_FINISHED) {
        switch (controller.advertising_step) {
            case 0:
                advertising_parameters();
                break;
            case 1:
                advertising_data();
                break;
            case 2:
                scan_response();
                break;
            case 3:
                hci_command(&hci_commands[LE_SET_ADV_ENABLE], 1);
                controller.reconnect = 0;
                break;
        }
        ++controller.advertising_step;
    }
}

/* Even steps issue a command. An event advances the odd waiting step.
 * Advertising parameters and data are sent together on step 18. */
void host_initialize(void)
{
    uint8_t step = controller.host->command;
    switch (step) {
        case 0:
            hci_command(&hci_commands[HCI_RESET]);
            controller.control_state = 0;
            controller.interrupt_state = 0;
            controller.host_pending = 0;
            break;
        case 2:
            select_address();
            hci_command(&hci_commands[READ_BT_ADDRESS]);
            break;
        case 4:
            hci_command(&hci_commands[READ_BUFFER_SIZE]);
            break;
        case 6:
            hci_command(&hci_commands[READ_LOCAL_VERSION]);
            break;
        case 8:
            hci_command(&hci_commands[READ_LOCAL_NAME]);
            break;
        case 10:
            hci_command(&hci_commands[SET_EVENT_MASK], UINT32_MAX, 0x3fffffff);
            break;
        case 12:
            hci_command(&hci_commands[WRITE_SIMPLE_PAIRING_MODE], 1);
            break;
        case 14:
            hci_command(&hci_commands[LE_READ_BUFFER_SIZE]);
            break;
        case 16:
            hci_command(&hci_commands[LE_SET_EVENT_MASK], 0x1ff, 0);
            break;
        case 18:
            advertising_parameters();
            controller.host->command = 19;
            step = 20;
            /* fall through */
        case 20:
            advertising_data();
            break;
        case 22:
            scan_response();
            break;
        case 24:
            hci_command(&hci_commands[LE_SET_ADV_ENABLE], !!controller.reconnect);
            controller.reconnect = 0;
            break;
        case 26:
            hci_command(&hci_commands[WRITE_LOCAL_NAME], local_name());
            break;
        case 28:
            hci_command(&hci_commands[WRITE_DEVICE_CLASS], device_class());
            break;
        case 30:
            hci_command(&hci_commands[WRITE_EXTENDED_INQUIRY_RESPONSE], 1, inquiry_response());
            break;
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
    controller.host->command = step + 1;
}
