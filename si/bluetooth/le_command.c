#include "bluetooth/le_command.h"
#include "bluetooth/le_adv.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/le_link_command.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_event.h"
#include "bluetooth/transport.h"
#include "driver/crypto.h"
#include <string.h>

enum {
    SET_MASK = 1,
    READ_BUFFERS,
    READ_FEATURES,
    SET_RANDOM_ADDRESS = 5,
    ADVERTISING_PARAMETERS,
    READ_TX_POWER,
    ADVERTISING_DATA,
    SCAN_RESPONSE,
    ADVERTISING_ENABLE,
    SCAN_PARAMETERS,
    SCAN_ENABLE,
    CREATE_LINK,
    CANCEL_LINK,
    READ_LIST_SIZE,
    CLEAR_LIST,
    ADD_TO_LIST,
    REMOVE_FROM_LIST,
    CONNECTION_UPDATE,
    CHANNEL_CLASSIFICATION,
    READ_CHANNEL_MAP,
    READ_PEER_FEATURES,
    ENCRYPT_BLOCK,
    RANDOM,
    START_ENCRYPTION,
    KEY_REPLY,
    KEY_REJECT,
    READ_STATES,
    RX_TEST,
    TX_TEST,
    TEST_END,
    PARAMETER_REPLY,
    PARAMETER_REJECT,
    SET_LENGTH,
    READ_DEFAULT_LENGTH,
    WRITE_DEFAULT_LENGTH,
    READ_PUBLIC_KEY,
    GENERATE_DHKEY,
    READ_MAX_LENGTH = 0x2f,
};
enum { DISALLOWED = 0x0c, MAX_TIME = 2120 };

static const char buffer_size_fields[] = "121";
static const char length_fields[] = "122";
static const char max_length_fields[] = "12222";
static const char channel_fields[] = "1Hc05";
static const char block_fields[] = "1c16";
static const char handle_fields[] = "12";

int le_command(uint16_t opcode, uint8_t *parameters, unsigned length)
{
    (void)length;
    int status = 0;
    unsigned command = opcode & 0x3ff;
    switch (command) {
        case SET_MASK:
            memcpy(le_info.event_mask, parameters, sizeof le_info.event_mask);
            break;
        case READ_BUFFERS:
            hci_command_complete(opcode, buffer_size_fields, 0, le_info.acl_size,
                                 le_info.acl_packets);
            return 1;
        case READ_FEATURES:
            hci_command_complete(opcode, local_feature_fields, 0, le_info.features);
            return 1;
        case SET_RANDOM_ADDRESS:
            memcpy(le_info.random_address, parameters, sizeof le_info.random_address);
            break;
        case ADVERTISING_PARAMETERS:
            status = le_adv_parameters(parameters);
            break;
        case READ_TX_POWER:
            hci_command_complete(opcode, opcode_reason, 0, le_info.tx_power);
            return 1;
        case ADVERTISING_DATA:
            le_adv_data(parameters);
            break;
        case SCAN_RESPONSE:
            le_scan_response(parameters);
            break;
        case ADVERTISING_ENABLE:
            status = parameters[0] ? le_adv_enable() : le_adv_disable();
            break;
        case SCAN_PARAMETERS:
        case SCAN_ENABLE:
            status = DISALLOWED;
            break;
        case CREATE_LINK:
            hci_command_status(opcode, DISALLOWED);
            return 1;
        case CANCEL_LINK:
            hci_command_complete(opcode, opcode_only, DISALLOWED);
            le_connection_complete(NULL, 2);
            return 1;
        case READ_LIST_SIZE:
            hci_command_complete(opcode, opcode_reason, 0, le_info.accept_capacity);
            return 1;
        case CLEAR_LIST:
            le_accept_init();
            break;
        case ADD_TO_LIST:
            le_accept_add(parameters);
            break;
        case REMOVE_FROM_LIST:
            status = le_accept_remove(parameters);
            break;
        case READ_CHANNEL_MAP: {
            uint8_t channels[5];
            status = le_read_channels(channels, parameters);
            hci_command_complete(opcode, channel_fields, status,
                                 bt_read16(parameters, 0) & HANDLE_MASK, channels);
            return 1;
        }
        case READ_PEER_FEATURES:
        case START_ENCRYPTION:
            hci_command_status(opcode, le_link_control(opcode, parameters));
            return 1;
        case ENCRYPT_BLOCK: {
            uint8_t output[16];
            aes_encrypt_block(parameters, parameters + 16, output);
            hci_command_complete(opcode, block_fields, 0, output);
            return 1;
        }
        case RANDOM: {
            uint8_t bytes[8];
            random_bytes(bytes, sizeof bytes);
            hci_command_complete(opcode, local_feature_fields, 0, bytes);
            return 1;
        }
        case KEY_REPLY:
        case KEY_REJECT:
        case SET_LENGTH:
            status = le_link_control(opcode, parameters);
            hci_command_complete(opcode, handle_fields, status,
                                 bt_read16(parameters, 0) & HANDLE_MASK);
            return 1;
        case READ_STATES:
            hci_command_complete(opcode, local_feature_fields, 0, le_info.supported_states);
            return 1;
        case TX_TEST:
            break;
        case READ_DEFAULT_LENGTH:
            hci_command_complete(opcode, length_fields, 0, le_default_length.octets,
                                 le_default_length.time);
            return 1;
        case WRITE_DEFAULT_LENGTH:
            le_write_default_length(parameters);
            break;
        case READ_PUBLIC_KEY:
        case GENERATE_DHKEY:
            hci_command_status(opcode, 0);
            return 1;
        case READ_MAX_LENGTH:
            hci_command_complete(opcode, max_length_fields, 0, LE_MAX_PAYLOAD, MAX_TIME,
                                 LE_MAX_PAYLOAD, MAX_TIME);
            return 1;
        case 4:
        case 0x30:
        case 0x31:
        case 0x32:
            return 0;
        default:
            /* Some command slots are accepted without a reply. */
            return command > 0 && command <= 0x34;
    }
    hci_command_complete(opcode, opcode_only, (uint8_t)status);
    return 1;
}
