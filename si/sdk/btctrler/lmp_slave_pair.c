#include "sdk/btctrler/lmp_slave_pair.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_pair.h"
#include "sdk/btctrler/lmp_pair_role.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include "sdk/ssp.h"
#include <string.h>

static void make_commitment(LmpConnection *connection, uint8_t *confirm_bit)
{
    lmp_random(connection->pairing->local_random);
    struct PairingState *pair = connection->pairing;
    f1_function(pair->local_key, pair->remote_key, pair->local_random, confirm_bit,
                pair->local_commitment);
}

/* The initial host reply owns its pairing record for the entire
 * transaction. Later rounds reload the owner after the radio calls. */
static void passkey_reply(LmpConnection *connection, const uint8_t code[4])
{
    struct PairingState *pair = connection->pairing;
    pair->passkey = bt_load32(code);
    if (pair->protocol == PAIR_PASSKEY) {
        lmp_random(pair->local_random);
        uint8_t confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
        /* The producer can change the protocol during the random draw. */
        if (pair->protocol == PAIR_PASSKEY)
            f1_function(pair->local_key, pair->remote_key, pair->local_random, &confirm_bit,
                        pair->local_commitment);
        lmp_response(connection, "1c16", LMP_SIMPLE_PAIRING_CONFIRM, pair->local_commitment);
    }
    connection->step = WAIT_PAIRING_NUMBER;
}

static void acknowledge_number(LmpConnection *connection)
{
    lmp_accept(connection, LMP_SIMPLE_PAIRING_NUMBER);
    lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_NUMBER,
                 connection->pairing->local_random);
}

static void accept_peer_check(LmpConnection *connection)
{
    lmp_accept_check(connection);
    connection->step = WAIT_DHKEY_ACCEPTED;
    connection->encryption_status |= LOCAL_CHALLENGE;
    lmp_pairing_complete(connection, 0);
}

static void confirmation(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                         const uint32_t *command)
{
    if (*command == HCI_USER_CONFIRMATION_REPLY)
        connection->pairing->local_confirm = CONFIRMED;
    else if (*command == HCI_USER_CONFIRMATION_NEGATIVE_REPLY)
        connection->pairing->local_confirm = DECLINED;
    if (opcode == LMP_DHKEY_CHECK)
        connection->pairing->remote_confirm = CONFIRMED;
    else if (extended == LMP_EXT_NUMERIC_FAILED)
        connection->pairing->remote_confirm = DECLINED;

    const struct PairingState *pair = connection->pairing;
    if (pair->remote_confirm == CONFIRMED) {
        if (pair->local_confirm == CONFIRMED) {
            accept_peer_check(connection);
        } else if (pair->local_confirm == DECLINED) {
            lmp_reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
            lmp_pairing_complete(connection, HCI_AUTHENTICATION_FAILURE);
        }
    } else if (pair->remote_confirm == DECLINED && pair->local_confirm) {
        lmp_pairing_complete(connection, HCI_AUTHENTICATION_FAILURE);
    }
}

static void send_capability(LmpConnection *connection, const LmpRequest *request)
{
    connection->pairing->local_capability = request->io.capability;
    connection->pairing->local_oob = request->io.oob;
    connection->pairing->local_authentication = request->io.authentication;
    lmp_select_protocol(connection->pairing);
    connection->transaction = !connection->role;
    lmp_response(connection, "b05", LMP_ESCAPE_EXTENDED, LMP_EXT_IO_RESPONSE,
                 connection->pairing->local_capability, connection->pairing->local_oob,
                 connection->pairing->local_authentication);
    lmp_prepare_public_key(connection);
}

static void send_commitment(LmpConnection *connection)
{
    /* The controller samples twice for numeric comparison and
     * sends only the second commitment. Both reads are observable. */
    make_commitment(connection, &(uint8_t){0});
    if (connection->pairing->protocol == PAIR_CONFIRM) {
        make_commitment(connection, &(uint8_t){0});
        lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                     connection->pairing->local_commitment);
        connection->step = WAIT_PAIRING_NUMBER;
    }
}

/* The steps up to the public keys. Returns false for any other step. */
static bool exchange_keys(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                          const uint32_t *command)
{
    switch (connection->step) {
        case WAIT_IO_CAPABILITY_REPLY:
            if (*command == HCI_IO_CAPABILITY_REPLY) {
                send_capability(connection, lmp_host_request(command));
                connection->step = WAIT_KEY_HEADER;
            }
            return true;
        case WAIT_KEY_HEADER:
            if (opcode == LMP_ENCAPSULATED_HEADER)
                connection->step = lmp_accept_key_header(connection);
            return true;
        case WAIT_KEY_PAYLOAD:
            if (opcode == LMP_ENCAPSULATED_PAYLOAD &&
                connection->pairing->remote_key_size == connection->pairing->length)
                connection->step = lmp_send_key_header(connection);
            return true;
        case WAIT_HEADER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_HEADER)
                connection->step = lmp_send_first_fragment(connection);
            return true;
        case WAIT_PAYLOAD_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_PAYLOAD &&
                lmp_send_next_fragment(connection))
                send_commitment(connection);
            return true;
        default:
            return false;
    }
}

/* The user enters the passkey in the first round. */
static void commitment_received(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    if (pair->protocol == PAIR_PASSKEY) {
        if (!pair->passkey_bit) {
            connection->step = WAIT_PASSKEY;
            lmp_emit_event(HCI_EVENT_PASSKEY_REQUEST, address_fields, connection->link->address);
            return;
        }
        lmp_random(pair->local_random);
        pair = connection->pairing;
        uint8_t confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
        f1_function(pair->local_key, pair->remote_key, pair->local_random, &confirm_bit,
                    pair->local_commitment);
        lmp_response(connection, "1c16", LMP_SIMPLE_PAIRING_CONFIRM,
                     connection->pairing->local_commitment);
    }
    connection->step = WAIT_PAIRING_NUMBER;
}

static void passkey_number(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    uint8_t confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
    uint8_t expected[16];
    ++pair->passkey_bit;
    f1_function(pair->remote_key, pair->local_key, pair->remote_random, &confirm_bit, expected);
    if (memcmp(expected, connection->pairing->remote_commitment, sizeof expected) != 0) {
        lmp_reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
        hci_event(HCI_EVENT_PAIRING_COMPLETE, "1A", HCI_AUTHENTICATION_FAILURE,
                  connection->link->address);
    } else {
        acknowledge_number(connection);
    }
    /* The responder advances the round even after reporting failure. */
    connection->step = connection->pairing->passkey_bit == PASSKEY_ROUNDS ? WAIT_DHKEY_CHECK
                                                                          : WAIT_PAIRING_CONFIRM;
}

static void number_received(LmpConnection *connection, const uint8_t *number)
{
    memcpy(connection->pairing->remote_random, number, sizeof connection->pairing->remote_random);
    const struct PairingState *pair = connection->pairing;
    if (pair->protocol == PAIR_CONFIRM) {
        acknowledge_number(connection);
        connection->step = WAIT_NUMBER_ACCEPTED;
    } else if (pair->protocol == PAIR_PASSKEY) {
        passkey_number(connection);
    }
}

/* Both sides show the same number, and their users compare it. */
static void request_confirmation(LmpConnection *connection)
{
    uint32_t value =
        g_function(connection->pairing->remote_key, connection->pairing->local_key,
                   connection->pairing->remote_random, connection->pairing->local_random);
    lmp_emit_event(HCI_EVENT_USER_CONFIRMATION_REQUEST, "A4", connection->link->address, value);
    connection->step = WAIT_USER_CONFIRMATION;
}

static void check_accepted(LmpConnection *connection, uint8_t opcode)
{
    if (opcode == LMP_REJECTED)
        cpu_assert_debug();
    lmp_derive_link_key(connection);
    connection->step = WAIT_CHALLENGE;
    connection->stage = LMP_CALCULATE_KEY;
    lmp_finish_pairing(connection);
}

void lmp_slave_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    const ReceivePacket *packet, const uint32_t *command)
{
    if (exchange_keys(connection, opcode, extended, command))
        return;
    switch (connection->step) {
        case WAIT_PAIRING_CONFIRM:
            if (opcode == LMP_SIMPLE_PAIRING_CONFIRM)
                commitment_received(connection);
            break;
        case WAIT_PASSKEY:
            if (*command == HCI_SEND_KEYPRESS_NOTIFICATION)
                lmp_response(connection, "111", LMP_ESCAPE_EXTENDED, LMP_EXT_KEYPRESS,
                             (uint8_t)lmp_host_request(command)->option);
            if (*command == HCI_USER_PASSKEY_REPLY)
                passkey_reply(connection, lmp_host_request(command)->passkey);
            break;
        case WAIT_PAIRING_NUMBER:
            if (opcode == LMP_SIMPLE_PAIRING_NUMBER)
                number_received(connection, packet->data + 1);
            break;
        case WAIT_NUMBER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_SIMPLE_PAIRING_NUMBER)
                request_confirmation(connection);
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
                lmp_pairing_complete(connection, HCI_AUTHENTICATION_FAILURE);
            break;
        case WAIT_DHKEY_ACCEPTED:
            if (extended == LMP_DHKEY_CHECK)
                check_accepted(connection, opcode);
            break;
        default:
            break;
    }
}
