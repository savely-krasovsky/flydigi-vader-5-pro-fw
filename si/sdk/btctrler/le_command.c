#include "btctrler/le_command.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/commands.h"
#include "btctrler/controller_mail.h"
#include "include_lib/btctrler/controller_port.h"
#include "btctrler/dispatch.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "btctrler/le_adv.h"
#include "btctrler/le_config.h"
#include "btctrler/le_connection.h"
#include "btctrler/le_length.h"
#include "btctrler/le_link_command.h"
#include "btctrler/link_control.h"
#include "btctrler/transport.h"
#include "driver/crypto.h"
#include <string.h>

static const char max_length_fields[] = "12222";

/* These handlers return 0 for a command that they do not have. */
static int advertising_command(uint16_t opcode, uint8_t *parameters)
{
    uint8_t status;
    switch (HCI_OPCODE_COMMAND(opcode)) {
        case LE_HCI_SET_ADV_PARAMETERS:
            status = le_adv_parameters(parameters);
            hci_command_complete(opcode, opcode_only, status);
            return 1;
        case LE_HCI_SET_ADV_DATA:
            le_adv_data(parameters);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_SET_SCAN_RESPONSE:
            le_scan_response(parameters);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_SET_ADV_ENABLE:
            status = parameters[0] ? le_adv_enable() : le_adv_disable();
            hci_command_complete(opcode, opcode_only, status);
            return 1;
        default:
            return 0;
    }
}

static int accept_list_command(uint16_t opcode, uint8_t *parameters)
{
    uint8_t status;
    switch (HCI_OPCODE_COMMAND(opcode)) {
        case LE_HCI_READ_ACCEPT_LIST_SIZE:
            hci_command_complete(opcode, "11", 0, le_info.accept_capacity);
            return 1;
        case LE_HCI_CLEAR_ACCEPT_LIST:
            le_accept_init();
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_ADD_TO_ACCEPT_LIST:
            le_accept_add(parameters);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_REMOVE_FROM_ACCEPT_LIST:
            status = le_accept_remove(parameters);
            hci_command_complete(opcode, opcode_only, status);
            return 1;
        default:
            return 0;
    }
}

static int link_command(uint16_t opcode, uint8_t *parameters)
{
    uint8_t status;
    switch (HCI_OPCODE_COMMAND(opcode)) {
        case LE_HCI_READ_CHANNELS: {
            uint8_t channels[5];
            status = le_read_channels(channels, parameters);
            hci_command_complete(opcode, "1Hc05", status, bt_read16(parameters, 0) & HANDLE_MASK,
                                 channels);
            return 1;
        }
        case LE_HCI_READ_REMOTE_FEATURES:
        case LE_HCI_START_ENCRYPTION:
            HCI_COMMAND_STATUS(opcode, le_link_control(opcode, parameters));
            return 1;
        case LE_HCI_KEY_REPLY:
        case LE_HCI_KEY_NEGATIVE_REPLY:
        case LE_HCI_SET_DATA_LENGTH:
            status = le_link_control(opcode, parameters);
            hci_command_complete(opcode, "12", status, bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case LE_HCI_READ_DEFAULT_LENGTH:
            hci_command_complete(opcode, "122", 0, le_suggested_tx_octets, le_suggested_tx_time);
            return 1;
        case LE_HCI_WRITE_DEFAULT_LENGTH:
            le_write_default_length(parameters);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_READ_MAX_LENGTH:
            hci_command_complete(opcode, max_length_fields, 0, LE_MAX_PAYLOAD, LE_MAX_TIME_US,
                                 LE_MAX_PAYLOAD, LE_MAX_TIME_US);
            return 1;
        default:
            return 0;
    }
}

int le_command(uint16_t opcode, uint8_t *parameters, unsigned length)
{
    (void)length;
    switch (HCI_OPCODE_COMMAND(opcode)) {
        case LE_HCI_SET_EVENT_MASK:
            memcpy(le_info.event_mask, parameters, sizeof le_info.event_mask);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_READ_BUFFER_SIZE:
            hci_command_complete(opcode, "121", 0, le_info.acl_size, le_info.acl_packets);
            return 1;
        case LE_HCI_READ_FEATURES:
            hci_command_complete(opcode, "1c08", 0, le_info.features);
            return 1;
        case LE_HCI_SET_RANDOM_ADDRESS:
            memcpy(le_info.random_address, parameters, sizeof le_info.random_address);
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_READ_TX_POWER:
            hci_command_complete(opcode, "11", 0, (uint8_t)le_info.tx_power);
            return 1;
        case LE_HCI_SET_SCAN_PARAMETERS:
        case LE_HCI_SET_SCAN_ENABLE:
            hci_command_complete(opcode, opcode_only, HCI_COMMAND_DISALLOWED);
            return 1;
        case LE_HCI_CREATE_CONNECTION:
            HCI_COMMAND_STATUS(opcode, HCI_COMMAND_DISALLOWED);
            return 1;
        case LE_HCI_CANCEL_CONNECTION:
            hci_command_complete(opcode, opcode_only, HCI_COMMAND_DISALLOWED);
            le_connection_complete(NULL, HCI_UNKNOWN_CONNECTION);
            return 1;
        case LE_HCI_ENCRYPT: {
            uint8_t output[16];
            aes_encrypt_block(parameters, parameters + 16, output);
            hci_command_complete(opcode, "1c16", 0, output);
            return 1;
        }
        case LE_HCI_RANDOM: {
            uint8_t bytes[8];
            random_bytes(bytes, sizeof bytes);
            hci_command_complete(opcode, "1c08", 0, bytes);
            return 1;
        }
        case LE_HCI_READ_STATES:
            hci_command_complete(opcode, "1c08", 0, le_info.supported_states);
            return 1;
        case LE_HCI_TRANSMITTER_TEST:
            hci_command_complete(opcode, opcode_only, 0);
            return 1;
        case LE_HCI_READ_PUBLIC_KEY:
        case LE_HCI_GENERATE_DHKEY:
            HCI_COMMAND_STATUS(opcode, 0);
            return 1;
        /* This controller does not have these. It takes the command and does
         * not complete it. */
        case LE_HCI_UPDATE_CONNECTION:
        case LE_HCI_SET_CHANNELS:
        case LE_HCI_RECEIVER_TEST:
        case LE_HCI_TEST_END:
        case LE_HCI_PARAMETER_REPLY:
        case LE_HCI_PARAMETER_NEGATIVE_REPLY:
        case LE_HCI_ADD_TO_RESOLVING_LIST:
        case LE_HCI_REMOVE_FROM_RESOLVING_LIST:
        case LE_HCI_CLEAR_RESOLVING_LIST:
        case LE_HCI_READ_RESOLVING_LIST_SIZE:
        case LE_HCI_READ_PEER_RESOLVABLE_ADDRESS:
        case LE_HCI_READ_LOCAL_RESOLVABLE_ADDRESS:
        case LE_HCI_SET_RESOLUTION_ENABLE:
        case LE_HCI_SET_RESOLVABLE_TIMEOUT:
        case LE_HCI_ENHANCED_RECEIVER_TEST:
        case LE_HCI_ENHANCED_TRANSMITTER_TEST:
            return 1;
        default:
            return advertising_command(opcode, parameters) ||
                   accept_list_command(opcode, parameters) || link_command(opcode, parameters);
    }
}

/* The parameters of HCI Disconnect and of the vendor control command. */
typedef struct {
    uint16_t handle;
    uint8_t value;
} __attribute__((packed)) LeControlRequest;

_Static_assert(sizeof(LeControlRequest) == 3 && offsetof(LeControlRequest, value) == 2,
               "LE control mailbox");

/* The commands of the host as a message with an argument in each word. The
 * data of advertising and a key are in the message itself. The parameters for
 * the start of encryption are behind a pointer. Advertising commands are not
 * completed on this way. */
void le_message(const uint32_t *message)
{
    uint16_t opcode = message[0];
    if (opcode == HCI_DISCONNECT) {
        LeControlRequest request = {message[1], message[2]};
        HCI_COMMAND_STATUS(opcode, le_link_control(opcode, (uint8_t *)&request));
        return;
    }
    switch (HCI_OPCODE_COMMAND(opcode)) {
        case LE_HCI_SET_ADV_PARAMETERS: {
            AdvParameters parameters;
            memcpy(&parameters, message + 1, sizeof parameters);
            le_adv_parameters((const uint8_t *)&parameters);
            break;
        }
        case LE_HCI_SET_ADV_DATA: {
            AdvData data;
            memcpy(&data, message + 1, sizeof data);
            le_adv_data((const uint8_t *)&data);
            break;
        }
        case LE_HCI_SET_SCAN_RESPONSE: {
            AdvData response;
            memcpy(&response, message + 1, sizeof response);
            le_scan_response((const uint8_t *)&response);
            break;
        }
        case LE_HCI_SET_ADV_ENABLE:
            if (message[1])
                le_adv_enable();
            else
                le_adv_disable();
            break;
        case LE_HCI_ENCRYPT: {
            uint8_t key[16], block[16], output[16];
            memcpy(key, message + 1, sizeof key);
            memcpy(block, message + 1 + sizeof key / sizeof *message, sizeof block);
            aes_encrypt_block(key, block, output);
            hci_command_complete(HCI_OPCODE(HCI_GROUP_LE, LE_HCI_ENCRYPT), "1c16", 0, output);
            break;
        }
        case LE_HCI_RANDOM: {
            uint8_t bytes[8];
            random_bytes(bytes, sizeof bytes);
            hci_command_complete(opcode, "1c08", 0, bytes);
            break;
        }
        case LE_HCI_START_ENCRYPTION:
            HCI_COMMAND_STATUS(opcode, le_link_control(opcode, (uint8_t *)message[1]));
            break;
        case LE_HCI_KEY_REPLY: {
            LeKeyReply reply;
            reply.handle = message[1];
            memcpy(reply.key, message + 2, sizeof reply.key);
            uint8_t *parameters = (uint8_t *)&reply;
            uint8_t status = le_link_control(opcode, parameters);
            hci_command_complete(opcode, "12", status, LE_COMMAND_HANDLE(parameters) & HANDLE_MASK);
            break;
        }
        case LE_HCI_KEY_NEGATIVE_REPLY: {
            /* A scalar changes the position of the reply in the mailbox frame. */
            struct {
                uint16_t handle;
            } reply = {message[1]};
            uint8_t *parameters = (uint8_t *)&reply;
            uint8_t status = le_link_control(opcode, parameters);
            hci_command_complete(opcode, "12", status, LE_COMMAND_HANDLE(parameters) & HANDLE_MASK);
            break;
        }
        case LE_HCI_READ_PUBLIC_KEY:
        case LE_HCI_GENERATE_DHKEY:
            HCI_COMMAND_STATUS(opcode, 0);
            break;
        case LE_HCI_VENDOR_CONTROL: {
            LeControlRequest request = {message[1], message[2]};
            HCI_COMMAND_STATUS(opcode, le_link_control(opcode, (uint8_t *)&request));
            break;
        }
        case LE_HCI_VENDOR_HOLD: {
            uint16_t parameters[] = {message[1], message[2]};
            HCI_COMMAND_STATUS(opcode, le_link_control(opcode, (uint8_t *)parameters));
            break;
        }
        default:
            break;
    }
}

/* The host only asks for the longest hold, after a connection update. */
void le_hold_connection(uint16_t handle)
{
    controller_post(CONTROLLER_LE_COMMAND, 3, HCI_OPCODE(HCI_GROUP_LE_VENDOR, LE_HCI_VENDOR_HOLD),
                    handle, UINT16_MAX);
}
