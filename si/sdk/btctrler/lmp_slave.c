#include "sdk/btctrler/lmp_slave.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_encryption.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_feature.h"
#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_receive.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/lmp_role.h"
#include "sdk/btctrler/lmp_slave_key.h"
#include "sdk/btctrler/lmp_slave_mode.h"
#include "sdk/btctrler/lmp_slave_pair.h"
#include "sdk/btctrler/lmp_slave_voice.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include "sdk/classic.h"
#include <string.h>

void lmp_slave_initial(LmpConnection *connection, const uint8_t *pin, uint8_t length)
{
    lmp_accept(connection, LMP_IN_RAND);
    classic_initialization_key(pin, connection->cipher->random, length, hci_info.address,
                               connection->cipher->initial);
}

static inline void challenge(LmpConnection *connection)
{
    lmp_random(connection->cipher->random);
    lmp_response(connection, "1c16", LMP_AU_RAND, connection->cipher->random);
    connection->step = WAIT_RESPONSE;
}

void lmp_calculate_key(LmpConnection *connection, uint8_t opcode)
{
    switch (connection->step) {
        case WAIT_CHALLENGE:
            if (opcode == LMP_AU_RAND)
                challenge(connection);
            break;
        case WAIT_RESPONSE:
            if (opcode != LMP_SRES)
                break;
            if (connection->cipher->match != RESPONSE_CORRECT) {
                lmp_detach(connection, HCI_AUTHENTICATION_FAILURE);
                return;
            }
            connection->state |= AUTHENTICATED;
            lmp_key_notification(connection);
            lmp_wait_mode(connection);
            lmp_cipher_close(connection);
            break;
        default:
            break;
    }
}

uint8_t lmp_supports_ssp(const LmpConnection *connection)
{
    if ((hci_info.features[0][6] & FEATURE_SIMPLE_PAIRING) &&
        (hci_info.features[1][0] & HOST_SIMPLE_PAIRING) &&
        (connection->features[6] & FEATURE_SIMPLE_PAIRING) &&
        (connection->extended_features[0] & HOST_SIMPLE_PAIRING))
        return 1;
    return 0;
}

static int establish(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                     const uint32_t *command)
{
    switch (connection->step) {
        case WAIT_HOST_CONNECTION:
            if (opcode == LMP_ACCEPTED && extended == LMP_HOST_CONNECTION_REQUEST)
                connection->step = WAIT_AUTHENTICATION;
            else if (opcode == LMP_HOST_CONNECTION_REQUEST) {
                lmp_connection_request(connection->link, LINK_TYPE_ACL);
                connection->step = WAIT_HOST_ACCEPTED;
            }
            break;
        case WAIT_HOST_ACCEPTED:
            if (*command != HCI_ACCEPT_CONNECTION)
                break;
            if (!lmp_host_request(command)->option) {
                lmp_role_switch(connection);
                break;
            }
            connection->transaction = !connection->role;
            lmp_accept(connection, LMP_HOST_CONNECTION_REQUEST);
            connection->step = WAIT_AUTHENTICATION;
            lmp_setup_complete(connection);
            break;
        case WAIT_AUTHENTICATION:
            if (extended == LMP_EXT_IO_REQUEST) {
                connection->step = WAIT_IO_CAPABILITY_REPLY;
                connection->stage = LMP_REMOTE_SSP;
            } else if (opcode == LMP_IN_RAND) {
                connection->step = REQUEST_PIN;
                connection->stage = LMP_REMOTE_PIN;
                return 1;
            } else if (opcode == LMP_AU_RAND) {
                connection->step = REQUEST_LINK_KEY;
                connection->stage = LMP_REMOTE_KEY;
                return 1;
            }
            if (*command == HCI_AUTHENTICATION_REQUESTED) {
                connection->encryption_status |= AUTHENTICATE_ON_CONNECT;
                lmp_key_request(connection->link);
                connection->step = WAIT_LINK_KEY;
            }
            break;
        case WAIT_LINK_KEY:
            if (*command == HCI_LINK_KEY_NEGATIVE_REPLY) {
                uint8_t step = REQUEST_PIN;
                uint8_t stage = LMP_LOCAL_PIN;
                if (lmp_supports_ssp(connection)) {
                    step = SEND_IO_CAPABILITY;
                    stage = LMP_LOCAL_SSP;
                }
                connection->step = step;
                connection->stage = stage;
            } else if (*command == HCI_LINK_KEY_REPLY) {
                connection->step = SEND_CHALLENGE;
                connection->stage = LMP_LOCAL_KEY;
                memcpy(connection->link_key, lmp_host_request(command)->key,
                       sizeof connection->link_key);
            } else {
                break;
            }
            return 1;
        default:
            break;
    }
    return 0;
}

static void remote_pin(LmpConnection *connection, uint8_t opcode, ReceivePacket *packet,
                       const uint32_t *command)
{
    switch (connection->step) {
        case REQUEST_PIN:
            lmp_emit_event(HCI_EVENT_PIN_REQUEST, address_fields, connection->link->address);
            connection->step = WAIT_PIN_REPLY;
            break;
        case WAIT_PIN_REPLY:
            if (*command == HCI_PIN_REPLY) {
                const LmpRequest *request = lmp_host_request(command);
                lmp_slave_initial(connection, request->pin.data, request->pin.length);
                connection->step = WAIT_COMBINATION;
            }
            break;
        case WAIT_COMBINATION:
            if (opcode == LMP_COMB_KEY) {
                lmp_slave_combination(connection, packet->data + 1);
                connection->step = WAIT_CHALLENGE;
            }
            break;
        case WAIT_CHALLENGE:
            if (opcode == LMP_AU_RAND)
                challenge(connection);
            break;
        case WAIT_RESPONSE:
            if (opcode == LMP_SRES) {
                if (connection->cipher->match == RESPONSE_CORRECT) {
                    lmp_wait_mode(connection);
                    lmp_key_notification(connection);
                }
                lmp_cipher_close(connection);
            }
            break;
        default:
            break;
    }
}

static void encrypted_switch(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case SEND_PAUSE_ENCRYPTION:
            connection->encryption_status |= RESTART_AFTER_SWITCH;
            lmp_pause_encryption(connection);
            connection->step = WAIT_STOP_ENCRYPTION;
            break;
        case WAIT_STOP_ENCRYPTION:
            if (opcode != LMP_STOP_ENCRYPTION)
                break;
            /* fall through */
        case SEND_ROLE_SWITCH:
            lmp_role_switch(connection);
            connection->step = WAIT_SWITCH_ACCEPTED;
            break;
        case WAIT_SWITCH_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_SWITCH_REQUEST) {
                connection->step = WAIT_START_ACCEPTED;
            } else if (opcode == LMP_REJECTED && extended == LMP_SWITCH_REQUEST) {
                lmp_resume_encryption(connection);
                connection->step = LMP_IDLE;
                connection->stage = LMP_CONNECTED;
            }
            break;
        case WAIT_START_ENCRYPTION:
            if (opcode == LMP_START_ENCRYPTION)
                lmp_slave_encryption_enabled(connection);
            break;
        default:
            break;
    }
}

static int connected(LmpConnection *connection, uint8_t opcode, ReceivePacket *packet)
{
    if (connection->switch_role) {
        connection->switch_role = 0;
        if (connection->encryption & ENCRYPTED) {
            connection->step = SEND_PAUSE_ENCRYPTION;
            connection->stage = LMP_ENCRYPTED_SWITCH;
            return 1;
        }
        lmp_role_request(connection);
        connection->step = WAIT_SLOT_OFFSET;
        connection->stage = LMP_ENCRYPTED_SWITCH;
    }
    switch (opcode) {
        case LMP_COMB_KEY:
            connection->step = SEND_COMBINATION;
            connection->stage = LMP_CHANGE_KEY;
            return 1;
        case LMP_AU_RAND:
            lmp_cipher_close(connection);
            break;
        case LMP_SCO_LINK_REQUEST:
            connection->step = REQUEST_HOST_ACCEPTANCE;
            connection->stage = LMP_REMOTE_SCO;
            return 1;
        case LMP_ESCAPE_EXTENDED:
            if (packet->data[1] == LMP_EXT_ESCO_REQUEST) {
                connection->step = REQUEST_HOST_ACCEPTANCE;
                connection->stage = LMP_REMOTE_ESCO;
                return 1;
            }
            if (packet->data[1] == LMP_EXT_REJECTED && packet->data[2] == LMP_EXT_ESCO_REQUEST) {
                connection->step = WAIT_REMOVE_ESCO_RESPONSE;
                connection->stage = LMP_CONNECTED;
            }
            break;
        default:
            break;
    }
    return 0;
}

int lmp_slave(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command)
{
    uint8_t opcode = 0, extended = 0, reason = 0;
    if (packet)
        lmp_decode(connection, packet, &opcode, &extended, &reason);
    int repeat = 0;
    do {
        switch (connection->stage) {
            case LMP_CONNECT:
                repeat = establish(connection, opcode, extended, command);
                break;
            case LMP_LOCAL_KEY:
                lmp_master_key(connection, opcode);
                return 0;
            case LMP_REMOTE_KEY:
                repeat = lmp_slave_key(connection, opcode, command);
                break;
            case LMP_REMOTE_PIN:
                remote_pin(connection, opcode, packet, command);
                return 0;
            case LMP_REMOTE_SSP:
                lmp_slave_pair(connection, opcode, extended, packet, command);
                return 0;
            case LMP_LOCAL_ENCRYPTION:
                repeat = lmp_master_encrypt(connection, opcode, extended, command);
                break;
            case LMP_REMOTE_ENCRYPTION:
                repeat = lmp_slave_encrypt(connection, opcode, extended);
                break;
            case LMP_ENCRYPTED_SWITCH:
                encrypted_switch(connection, opcode, extended);
                return 0;
            case LMP_CONNECTED:
                repeat = connected(connection, opcode, packet);
                break;
            case LMP_CALCULATE_KEY:
                lmp_calculate_key(connection, opcode);
                return 0;
            case LMP_REMOTE_SCO:
                lmp_remote_sco(connection, opcode, extended, packet, command);
                return 0;
            case LMP_REMOTE_ESCO:
                lmp_remote_esco(connection, extended, reason, packet, command);
                return 0;
            case LMP_DISCONNECT:
                break;
            default:
                cpu_assert_debug();
                for (;;) {
                }
        }
    } while (repeat == 1);
    return repeat;
}
