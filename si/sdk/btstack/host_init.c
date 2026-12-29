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
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "system/connection.h"

/* The events the controller reports, one bit each: all that the
 * specification defines. */
#define EVENT_MASK_LOW  UINT32_MAX
#define EVENT_MASK_HIGH 0x3fffffff
#define LE_EVENT_MASK   0x1ff

/* Incoming connections must see the active host before the application
 * publishes the request. The transport can replace it before startup ends. */
void host_activate(void)
{
    volatile HciHost *host = host_state.driver;
    host->command = HOST_FINISHED;
    host->state = HOST_ACTIVE;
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
            hci_set_address(classic_local_address());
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
        host_configured();
        host_activate();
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
