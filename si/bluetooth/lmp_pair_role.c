#include "bluetooth/lmp_pair.h"
#include "bluetooth/link_control.h"
#include "reconstruction/catalog.h"
#include "bluetooth/bulk.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_legacy.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_receive.h"
#include "bluetooth/lmp_slave.h"
#include "bluetooth/transport.h"
#include "sdk/ssp.h"
#include "system/fault.h"
#include <string.h>

enum {
    IO_REQUEST_EVENT = 49,
    CONFIRM_REQUEST_EVENT = 51,
    PASSKEY_REQUEST_EVENT = 52,
    PAIRING_COMPLETE = 54,
    EXT_IO_REQUEST = 25,
    EXT_IO_RESPONSE = 26,
    EXT_CONFIRM_FAILED = 27,
    EXT_KEYPRESS = 30,
    AUTHENTICATION_FAILURE = 5,
    CONFIRMED = 's',
    DECLINED = 'f',
    KEY_FRAGMENT = 16,
    LOCAL_CHALLENGE = 1 << 10,
};

static inline void set_capability(struct PairingState *pair, const LmpRequest *request)
{
    pair->local_capability = request->io.capability;
    pair->local_oob = request->io.oob;
    pair->local_authentication = request->io.authentication;
}

static inline enum LmpStep send_header(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    lmp_response(connection, catalog.literals.four_bytes, LMP_ENCAPSULATED_HEADER, pair->major_type,
                 pair->minor_type, pair->length);
    return WAIT_HEADER_ACCEPTED;
}

static inline enum LmpStep accept_header(LmpConnection *connection)
{
    lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED,
                 LMP_ENCAPSULATED_HEADER >> 1);
    return WAIT_KEY_PAYLOAD;
}

static inline enum LmpStep first_fragment(LmpConnection *connection)
{
    lmp_response(connection, catalog.lmp_block_fields, LMP_ENCAPSULATED_PAYLOAD,
                 connection->pairing->local_key);
    connection->pairing->local_key_size = KEY_FRAGMENT;
    return WAIT_PAYLOAD_ACCEPTED;
}

static inline bool next_fragment(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    lmp_response(connection, catalog.lmp_block_fields, LMP_ENCAPSULATED_PAYLOAD,
                 pair->local_key + pair->local_key_size);
    pair = connection->pairing;
    pair->local_key_size += KEY_FRAGMENT;
    return pair->local_key_size == pair->length;
}

static inline void derive_as_slave(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    f2_function(pair->shared_key, pair->remote_random, pair->local_random,
                connection->link->address, hci_info.address, connection->link_key);
}

static inline void derive_as_master(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    f2_function(pair->shared_key, pair->local_random, pair->remote_random, hci_info.address,
                connection->link->address, connection->link_key);
}

static inline void finish_pairing(LmpConnection *connection)
{
    connection->encryption_status |= ACL_PAUSED;
    lmp_free(connection->pairing);
    connection->pairing = NULL;
}

static inline void pairing_complete(LmpConnection *connection, int status)
{
    lmp_emit_event(PAIRING_COMPLETE, catalog.literals.local_address_fields, status,
                   connection->link->address);
}

static inline void reject_pairing(LmpConnection *connection, enum LmpOpcode opcode)
{
    lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, opcode >> 1,
                 AUTHENTICATION_FAILURE);
}

int lmp_master_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command)
{
    enum LmpStep next;
    switch (connection->step) {
        default:
            return 0;
        case SEND_IO_CAPABILITY:
            lmp_emit_event(IO_REQUEST_EVENT, catalog.address_fields, connection->link->address);
            next = WAIT_IO_CAPABILITY_REPLY;
            break;
        case WAIT_IO_CAPABILITY_REPLY: {
            if (*command != HCI_IO_CAPABILITY_REPLY)
                return 0;
            struct PairingState *pair = lmp_malloc(sizeof *pair);
            connection->pairing = pair;
            if (!pair)
                cpu_assert_debug();
            set_capability(pair, lmp_host_request(command));
            lmp_request(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                        EXT_IO_REQUEST, pair->local_capability, pair->local_oob,
                        pair->local_authentication);
            lmp_prepare_public_key(connection);
            next = WAIT_IO_CAPABILITY;
            break;
        }
        case WAIT_IO_CAPABILITY:
            if (extended != EXT_IO_RESPONSE)
                return 0;
            lmp_receive_capability(connection, packet->data + 2);
            next = send_header(connection);
            break;
        case WAIT_HEADER_ACCEPTED:
            if (opcode != LMP_ACCEPTED || extended != LMP_ENCAPSULATED_HEADER)
                return 0;
            next = first_fragment(connection);
            break;
        case WAIT_PAYLOAD_ACCEPTED:
            if (opcode != LMP_ACCEPTED || extended != LMP_ENCAPSULATED_PAYLOAD ||
                !next_fragment(connection))
                return 0;
            connection->step = WAIT_KEY_HEADER;
            return 0;
        case WAIT_KEY_HEADER:
            if (opcode != LMP_ENCAPSULATED_HEADER)
                return 0;
            next = accept_header(connection);
            break;
        case WAIT_KEY_PAYLOAD:
            if (opcode != LMP_ENCAPSULATED_PAYLOAD ||
                connection->pairing->remote_key_size != connection->pairing->length ||
                connection->pairing->protocol != PAIR_CONFIRM)
                return 0;
            next = WAIT_PAIRING_CONFIRM;
            break;
        case WAIT_PAIRING_CONFIRM:
            if (opcode != LMP_SIMPLE_PAIRING_CONFIRM)
                return 0;
            switch (connection->pairing->protocol) {
                case PAIR_CONFIRM:
                    lmp_random(connection->pairing->local_random);
                    /* fall through */
                case PAIR_PASSKEY:
                    lmp_response(connection, catalog.lmp_block_fields, LMP_SIMPLE_PAIRING_NUMBER,
                                 connection->pairing->local_random);
            }
            connection->step = WAIT_NUMBER_ACCEPTED;
            return 0;
        case WAIT_NUMBER_ACCEPTED:
            if (extended != LMP_SIMPLE_PAIRING_NUMBER)
                return 0;
            connection->step = WAIT_PAIRING_NUMBER;
            return 0;
        case WAIT_PAIRING_NUMBER: {
            if (opcode != LMP_SIMPLE_PAIRING_NUMBER)
                return 0;
            enum PairingAction action = lmp_verify_number(connection);
            if (action == PAIR_CHECK) {
                next = WAIT_DHKEY_ACCEPTED;
                break;
            }
            if (action == PAIR_NEXT_ROUND) {
                connection->step = WAIT_PAIRING_CONFIRM;
                return 0;
            }
            if (action == PAIR_ASK_USER) {
                next = WAIT_USER_CONFIRMATION;
                break;
            }
            return 0;
        }
        case WAIT_USER_CONFIRMATION:
            if (*command == HCI_USER_CONFIRMATION_REPLY) {
                connection->pairing->local_confirm = CONFIRMED;
                lmp_request_check(connection);
                next = WAIT_DHKEY_ACCEPTED;
                break;
            }
            if (*command == HCI_USER_CONFIRMATION_NEGATIVE_REPLY) {
                connection->pairing->local_confirm = DECLINED;
                reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
                lmp_detach(connection, AUTHENTICATION_FAILURE);
            }
            return 0;
        case WAIT_DHKEY_ACCEPTED:
            if (opcode != LMP_ACCEPTED || extended != LMP_DHKEY_CHECK)
                return 0;
            connection->step = WAIT_DHKEY_CHECK;
            return 0;
        case WAIT_DHKEY_CHECK:
            if (opcode != LMP_DHKEY_CHECK)
                return 0;
            if (!lmp_verify_check(connection, packet->data + 1)) {
                reject_pairing(connection, LMP_DHKEY_CHECK);
                return 0;
            }
            lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED,
                         LMP_DHKEY_CHECK >> 1);
            pairing_complete(connection, 0);
            if (connection->role)
                derive_as_slave(connection);
            else
                derive_as_master(connection);
            connection->step = SEND_CHALLENGE;
            connection->stage = LMP_LOCAL_KEY;
            finish_pairing(connection);
            return 1;
    }
    connection->step = next;
    return 0;
}

static inline void make_commitment(LmpConnection *connection, uint8_t *confirm_bit)
{
    lmp_random(connection->pairing->local_random);
    struct PairingState *pair = connection->pairing;
    f1_function(pair->local_key, pair->remote_key, pair->local_random, confirm_bit,
                pair->local_commitment);
}

/* The initial host reply owns its pairing record for the entire
 * transaction. Later rounds reload the owner after the radio calls. */
static inline void passkey_reply(LmpConnection *connection, const uint8_t code[4])
{
    struct PairingState *pair = connection->pairing;
    pair->passkey = (uint32_t)code[3] << 24 | code[2] << 16 | code[1] << 8 | code[0];
    if (pair->protocol == PAIR_PASSKEY) {
        lmp_random(pair->local_random);
        uint8_t confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
        /* The producer can change the protocol during the random draw. */
        if (pair->protocol == PAIR_PASSKEY)
            f1_function(pair->local_key, pair->remote_key, pair->local_random, &confirm_bit,
                        pair->local_commitment);
        lmp_response(connection, catalog.literals.block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                     pair->local_commitment);
    }
    connection->step = WAIT_PAIRING_NUMBER;
}

static inline void acknowledge_number(LmpConnection *connection)
{
    lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED,
                 LMP_SIMPLE_PAIRING_NUMBER >> 1);
    lmp_response(connection, catalog.lmp_block_fields, LMP_SIMPLE_PAIRING_NUMBER,
                 connection->pairing->local_random);
}

static inline void accept_peer_check(LmpConnection *connection)
{
    lmp_accept_check(connection);
    connection->step = WAIT_DHKEY_ACCEPTED;
    connection->encryption_status |= LOCAL_CHALLENGE;
    pairing_complete(connection, 0);
}

static inline void confirmation(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                                const uint32_t *command)
{
    if (*command == HCI_USER_CONFIRMATION_REPLY)
        connection->pairing->local_confirm = CONFIRMED;
    else if (*command == HCI_USER_CONFIRMATION_NEGATIVE_REPLY)
        connection->pairing->local_confirm = DECLINED;
    if (opcode == LMP_DHKEY_CHECK)
        connection->pairing->remote_confirm = CONFIRMED;
    else if (extended == EXT_CONFIRM_FAILED)
        connection->pairing->remote_confirm = DECLINED;

    const struct PairingState *pair = connection->pairing;
    if (pair->remote_confirm == CONFIRMED) {
        if (pair->local_confirm == CONFIRMED) {
            accept_peer_check(connection);
        } else if (pair->local_confirm == DECLINED) {
            reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
            pairing_complete(connection, AUTHENTICATION_FAILURE);
        }
    } else if (pair->remote_confirm == DECLINED && pair->local_confirm) {
        pairing_complete(connection, AUTHENTICATION_FAILURE);
    }
}

void lmp_slave_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command)
{
    switch (connection->step) {
        case WAIT_IO_CAPABILITY_REPLY: {
            if (*command != HCI_IO_CAPABILITY_REPLY)
                break;
            const LmpRequest *request = lmp_host_request(command);
            connection->pairing->local_capability = request->io.capability;
            connection->pairing->local_oob = request->io.oob;
            connection->pairing->local_authentication = request->io.authentication;
            lmp_select_protocol(connection->pairing);
            connection->transaction = !connection->role;
            lmp_response(connection, catalog.literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                         EXT_IO_RESPONSE, connection->pairing->local_capability,
                         connection->pairing->local_oob, connection->pairing->local_authentication);
            lmp_prepare_public_key(connection);
            connection->step = WAIT_KEY_HEADER;
            break;
        }
        case WAIT_KEY_HEADER:
            if (opcode == LMP_ENCAPSULATED_HEADER)
                connection->step = accept_header(connection);
            break;
        case WAIT_KEY_PAYLOAD:
            if (opcode == LMP_ENCAPSULATED_PAYLOAD &&
                connection->pairing->remote_key_size == connection->pairing->length)
                connection->step = send_header(connection);
            break;
        case WAIT_HEADER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_HEADER)
                connection->step = first_fragment(connection);
            break;
        case WAIT_PAYLOAD_ACCEPTED:
            if (opcode != LMP_ACCEPTED || extended != LMP_ENCAPSULATED_PAYLOAD ||
                !next_fragment(connection))
                break;
            /* The controller samples twice for numeric comparison and
             * sends only the second commitment. Both reads are observable. */
            make_commitment(connection, &(uint8_t){0});
            if (connection->pairing->protocol == PAIR_CONFIRM) {
                make_commitment(connection, &(uint8_t){0});
                lmp_response(connection, catalog.lmp_block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                             connection->pairing->local_commitment);
                connection->step = WAIT_PAIRING_NUMBER;
            }
            break;
        case WAIT_PAIRING_CONFIRM: {
            if (opcode != LMP_SIMPLE_PAIRING_CONFIRM)
                break;
            struct PairingState *pair = connection->pairing;
            if (pair->protocol == PAIR_PASSKEY) {
                if (!pair->passkey_bit) {
                    connection->step = WAIT_PASSKEY;
                    lmp_emit_event(PASSKEY_REQUEST_EVENT, catalog.address_fields,
                                   connection->link->address);
                    break;
                }
                lmp_random(pair->local_random);
                pair = connection->pairing;
                uint8_t confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
                f1_function(pair->local_key, pair->remote_key, pair->local_random, &confirm_bit,
                            pair->local_commitment);
                lmp_response(connection, catalog.literals.block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                             connection->pairing->local_commitment);
            }
            connection->step = WAIT_PAIRING_NUMBER;
            break;
        }
        case WAIT_PASSKEY:
            if (*command == HCI_SEND_KEYPRESS_NOTIFICATION)
                lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_ESCAPE_EXTENDED,
                             EXT_KEYPRESS, (uint8_t)lmp_host_request(command)->option);
            if (*command == HCI_USER_PASSKEY_REPLY)
                passkey_reply(connection, lmp_host_request(command)->passkey);
            break;
        case WAIT_PAIRING_NUMBER: {
            if (opcode != LMP_SIMPLE_PAIRING_NUMBER)
                break;
            memcpy(connection->pairing->remote_random, packet->data + 1,
                   sizeof connection->pairing->remote_random);
            struct PairingState *pair = connection->pairing;
            if (pair->protocol == PAIR_CONFIRM) {
                acknowledge_number(connection);
                connection->step = WAIT_NUMBER_ACCEPTED;
            } else if (pair->protocol == PAIR_PASSKEY) {
                uint8_t confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
                uint8_t expected[16];
                ++pair->passkey_bit;
                f1_function(pair->remote_key, pair->local_key, pair->remote_random, &confirm_bit,
                            expected);
                if (memcmp(expected, connection->pairing->remote_commitment, sizeof expected)) {
                    reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
                    hci_event(PAIRING_COMPLETE, catalog.literals.local_address_fields,
                              AUTHENTICATION_FAILURE, connection->link->address);
                } else {
                    acknowledge_number(connection);
                }
                /* The responder advances the round even after reporting failure. */
                connection->step = connection->pairing->passkey_bit == PASSKEY_ROUNDS
                                       ? WAIT_DHKEY_CHECK
                                       : WAIT_PAIRING_CONFIRM;
            }
            break;
        }
        case WAIT_NUMBER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_SIMPLE_PAIRING_NUMBER) {
                uint32_t value = g_function(
                    connection->pairing->remote_key, connection->pairing->local_key,
                    connection->pairing->remote_random, connection->pairing->local_random);
                lmp_emit_event(CONFIRM_REQUEST_EVENT, catalog.literals.pairing_number_fields,
                               connection->link->address, value);
                connection->step = WAIT_USER_CONFIRMATION;
            }
            break;
        case WAIT_USER_CONFIRMATION:
            confirmation(connection, opcode, extended, command);
            break;
        case WAIT_DHKEY_CHECK:
            if (opcode != LMP_DHKEY_CHECK)
                break;
            if (lmp_verify_check(connection, packet->data + 1))
                accept_peer_check(connection);
            else
                pairing_complete(connection, AUTHENTICATION_FAILURE);
            break;
        case WAIT_DHKEY_ACCEPTED:
            if (extended != LMP_DHKEY_CHECK)
                break;
            if (opcode == LMP_REJECTED)
                cpu_assert_debug();
            if (connection->role)
                derive_as_slave(connection);
            else
                derive_as_master(connection);
            connection->step = WAIT_CHALLENGE;
            connection->stage = LMP_CALCULATE_KEY;
            finish_pairing(connection);
            break;
    }
}
