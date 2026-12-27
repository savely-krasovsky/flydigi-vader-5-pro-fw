#include "bluetooth/lmp_pair.h"
#include "reconstruction/literals.h"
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
    IO_REPLY = 0x42b,
    CONFIRM_REPLY = 0x42c,
    CONFIRM_NEGATIVE = 0x42d,
    PASSKEY_REPLY = 0x42e,
    KEYPRESS_NOTIFICATION = 0xc60,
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
};

static void failed(void)
{
    cpu_assert_debug();
    for (;;) {
    }
}

static void set_capability(struct PairingState *pair, const LmpRequest *request)
{
    pair->local_capability = request->io.capability;
    pair->local_oob = request->io.oob;
    pair->local_authentication = request->io.authentication;
}

static void send_header(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    lmp_response(connection, literals.four_bytes, LMP_ENCAPSULATED_HEADER, pair->major_type,
                 pair->minor_type, pair->length);
    connection->step = WAIT_HEADER_ACCEPTED;
}

static void accept_header(LmpConnection *connection)
{
    lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_ENCAPSULATED_HEADER >> 1);
    connection->step = WAIT_KEY_PAYLOAD;
}

static void first_fragment(LmpConnection *connection)
{
    lmp_response(connection, lmp_block_fields, LMP_ENCAPSULATED_PAYLOAD,
                 connection->pairing->local_key);
    connection->pairing->local_key_size = KEY_FRAGMENT;
    connection->step = WAIT_PAYLOAD_ACCEPTED;
}

static bool next_fragment(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    lmp_response(connection, lmp_block_fields, LMP_ENCAPSULATED_PAYLOAD,
                 pair->local_key + pair->local_key_size);
    pair->local_key_size += KEY_FRAGMENT;
    return pair->local_key_size == pair->length;
}

static void derive_link_key(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    uint8_t *peer = connection->link->address;
    if (connection->role)
        f2_function(pair->shared_key, pair->remote_random, pair->local_random, peer,
                    hci_info.address, connection->link_key);
    else
        f2_function(pair->shared_key, pair->local_random, pair->remote_random, hci_info.address,
                    peer, connection->link_key);
    connection->encryption |= 2;
    lmp_free(pair);
    connection->pairing = NULL;
}

static void pairing_complete(LmpConnection *connection, int status)
{
    lmp_emit_event(PAIRING_COMPLETE, literals.local_address_fields, status,
                   connection->link->address);
}

static void reject_pairing(LmpConnection *connection, enum LmpOpcode opcode)
{
    lmp_response(connection, literals.ll_vendor_fields, LMP_REJECTED, opcode >> 1,
                 AUTHENTICATION_FAILURE);
}

int lmp_master_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const LmpRequest *request)
{
    struct PairingState *pair = connection->pairing;
    switch (connection->step) {
        case SEND_IO_CAPABILITY:
            lmp_emit_event(IO_REQUEST_EVENT, address_fields, connection->link->address);
            connection->step = WAIT_IO_CAPABILITY_REPLY;
            break;
        case WAIT_IO_CAPABILITY_REPLY:
            if (request->opcode != IO_REPLY)
                break;
            connection->pairing = pair = lmp_malloc(sizeof *pair);
            if (!pair)
                failed();
            set_capability(pair, request);
            lmp_request(connection, literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                        EXT_IO_REQUEST, pair->local_capability, pair->local_oob,
                        pair->local_authentication);
            lmp_prepare_public_key(connection);
            connection->step = WAIT_IO_CAPABILITY;
            break;
        case WAIT_IO_CAPABILITY:
            if (extended == EXT_IO_RESPONSE) {
                lmp_receive_capability(connection, packet->data + 2);
                send_header(connection);
            }
            break;
        case WAIT_HEADER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_HEADER)
                first_fragment(connection);
            break;
        case WAIT_PAYLOAD_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_PAYLOAD &&
                next_fragment(connection))
                connection->step = WAIT_KEY_HEADER;
            break;
        case WAIT_KEY_HEADER:
            if (opcode == LMP_ENCAPSULATED_HEADER)
                accept_header(connection);
            break;
        case WAIT_KEY_PAYLOAD:
            if (opcode == LMP_ENCAPSULATED_PAYLOAD && pair->remote_key_size == pair->length &&
                pair->protocol == PAIR_CONFIRM)
                connection->step = WAIT_PAIRING_CONFIRM;
            break;
        case WAIT_PAIRING_CONFIRM:
            if (opcode != LMP_SIMPLE_PAIRING_CONFIRM)
                break;
            if (pair->protocol == PAIR_CONFIRM)
                lmp_random(pair->local_random);
            if (pair->protocol == PAIR_CONFIRM || pair->protocol == PAIR_PASSKEY)
                lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_NUMBER,
                             pair->local_random);
            connection->step = WAIT_NUMBER_ACCEPTED;
            break;
        case WAIT_NUMBER_ACCEPTED:
            if (extended == LMP_SIMPLE_PAIRING_NUMBER)
                connection->step = WAIT_PAIRING_NUMBER;
            break;
        case WAIT_PAIRING_NUMBER:
            if (opcode != LMP_SIMPLE_PAIRING_NUMBER)
                break;
            switch (lmp_verify_number(connection)) {
                case PAIR_CHECK:
                    connection->step = WAIT_DHKEY_ACCEPTED;
                    break;
                case PAIR_ASK_USER:
                    connection->step = WAIT_USER_CONFIRMATION;
                    break;
                case PAIR_NEXT_ROUND:
                    connection->step = WAIT_PAIRING_CONFIRM;
                    break;
                case PAIR_REJECT:
                    break;
            }
            break;
        case WAIT_USER_CONFIRMATION:
            if (request->opcode == CONFIRM_REPLY) {
                pair->local_confirm = CONFIRMED;
                lmp_request_check(connection);
                connection->step = WAIT_DHKEY_ACCEPTED;
            } else if (request->opcode == CONFIRM_NEGATIVE) {
                pair->local_confirm = DECLINED;
                reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
                lmp_detach(connection, AUTHENTICATION_FAILURE);
            }
            break;
        case WAIT_DHKEY_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_DHKEY_CHECK)
                connection->step = WAIT_DHKEY_CHECK;
            break;
        case WAIT_DHKEY_CHECK:
            if (opcode != LMP_DHKEY_CHECK)
                break;
            if (!lmp_verify_check(connection, packet->data + 1)) {
                reject_pairing(connection, LMP_DHKEY_CHECK);
                break;
            }
            lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_DHKEY_CHECK >> 1);
            pairing_complete(connection, 0);
            derive_link_key(connection);
            connection->step = SEND_CHALLENGE;
            connection->stage = LMP_LOCAL_KEY;
            return 1;
    }
    return 0;
}

static void make_commitment(struct PairingState *pair, uint8_t z)
{
    lmp_random(pair->local_random);
    f1_function(pair->local_key, pair->remote_key, pair->local_random, &z, pair->local_commitment);
}

static void send_commitment(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    if (pair->protocol == PAIR_PASSKEY) {
        uint8_t z = passkey_round(pair->passkey, pair->passkey_bit);
        make_commitment(pair, z);
        lmp_response(connection, literals.block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                     pair->local_commitment);
    }
    connection->step = WAIT_PAIRING_NUMBER;
}

static void acknowledge_number(LmpConnection *connection)
{
    lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_SIMPLE_PAIRING_NUMBER >> 1);
    lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_NUMBER,
                 connection->pairing->local_random);
}

static void peer_number(LmpConnection *connection, const uint8_t *number)
{
    memcpy(connection->pairing->remote_random, number, sizeof connection->pairing->remote_random);
    struct PairingState *pair = connection->pairing;
    if (pair->protocol == PAIR_PASSKEY) {
        uint8_t confirm_bit = passkey_round(pair->passkey, pair->passkey_bit);
        uint8_t expected[16];
        ++pair->passkey_bit;
        f1_function(pair->remote_key, pair->local_key, pair->remote_random, &confirm_bit, expected);
        if (memcmp(expected, connection->pairing->remote_commitment, sizeof expected)) {
            reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
            hci_event(PAIRING_COMPLETE, literals.local_address_fields, AUTHENTICATION_FAILURE,
                      connection->link->address);
        } else {
            acknowledge_number(connection);
        }
        /* The responder advances the round even after reporting failure. */
        connection->step = connection->pairing->passkey_bit == PASSKEY_ROUNDS
                               ? WAIT_DHKEY_CHECK
                               : WAIT_PAIRING_CONFIRM;
    } else if (pair->protocol == PAIR_CONFIRM) {
        acknowledge_number(connection);
        connection->step = WAIT_NUMBER_ACCEPTED;
    }
}

static void accept_peer_check(LmpConnection *connection)
{
    lmp_accept_check(connection);
    connection->step = WAIT_DHKEY_ACCEPTED;
    connection->encryption_flags |= 4;
    pairing_complete(connection, 0);
}

static void confirmation(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                         const LmpRequest *request)
{
    struct PairingState *pair = connection->pairing;
    if (request->opcode == CONFIRM_REPLY)
        pair->local_confirm = CONFIRMED;
    else if (request->opcode == CONFIRM_NEGATIVE)
        pair->local_confirm = DECLINED;
    if (opcode == LMP_DHKEY_CHECK)
        pair->remote_confirm = CONFIRMED;
    else if (extended == EXT_CONFIRM_FAILED)
        pair->remote_confirm = DECLINED;

    if (!pair->local_confirm || !pair->remote_confirm)
        return;
    if (pair->remote_confirm == DECLINED) {
        pairing_complete(connection, AUTHENTICATION_FAILURE);
    } else if (pair->local_confirm == DECLINED) {
        reject_pairing(connection, LMP_SIMPLE_PAIRING_NUMBER);
        pairing_complete(connection, AUTHENTICATION_FAILURE);
    } else {
        accept_peer_check(connection);
    }
}

void lmp_slave_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const LmpRequest *request)
{
    struct PairingState *pair = connection->pairing;
    switch (connection->step) {
        case WAIT_IO_CAPABILITY_REPLY:
            if (request->opcode != IO_REPLY)
                break;
            set_capability(pair, request);
            lmp_select_protocol(pair);
            connection->transaction = !connection->role;
            lmp_response(connection, literals.extended_reject_fields, LMP_ESCAPE_EXTENDED,
                         EXT_IO_RESPONSE, pair->local_capability, pair->local_oob,
                         pair->local_authentication);
            lmp_prepare_public_key(connection);
            connection->step = WAIT_KEY_HEADER;
            break;
        case WAIT_KEY_HEADER:
            if (opcode == LMP_ENCAPSULATED_HEADER)
                accept_header(connection);
            break;
        case WAIT_KEY_PAYLOAD:
            if (opcode == LMP_ENCAPSULATED_PAYLOAD && pair->remote_key_size == pair->length)
                send_header(connection);
            break;
        case WAIT_HEADER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_ENCAPSULATED_HEADER)
                first_fragment(connection);
            break;
        case WAIT_PAYLOAD_ACCEPTED:
            if (opcode != LMP_ACCEPTED || extended != LMP_ENCAPSULATED_PAYLOAD ||
                !next_fragment(connection))
                break;
            /* The controller samples twice for numeric comparison and
             * sends only the second commitment. Both reads are observable. */
            make_commitment(pair, 0);
            if (pair->protocol == PAIR_CONFIRM) {
                make_commitment(pair, 0);
                lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                             pair->local_commitment);
                connection->step = WAIT_PAIRING_NUMBER;
            }
            break;
        case WAIT_PAIRING_CONFIRM:
            if (opcode != LMP_SIMPLE_PAIRING_CONFIRM)
                break;
            if (pair->protocol == PAIR_PASSKEY && !pair->passkey_bit) {
                connection->step = WAIT_PASSKEY;
                lmp_emit_event(PASSKEY_REQUEST_EVENT, address_fields, connection->link->address);
            } else {
                send_commitment(connection);
            }
            break;
        case WAIT_PASSKEY:
            if (request->opcode == KEYPRESS_NOTIFICATION)
                lmp_response(connection, literals.ll_vendor_fields, LMP_ESCAPE_EXTENDED,
                             EXT_KEYPRESS, (uint8_t)request->option);
            if (request->opcode == PASSKEY_REPLY) {
                pair->passkey = request->option;
                send_commitment(connection);
            }
            break;
        case WAIT_PAIRING_NUMBER:
            if (opcode == LMP_SIMPLE_PAIRING_NUMBER)
                peer_number(connection, packet->data + 1);
            break;
        case WAIT_NUMBER_ACCEPTED:
            if (opcode == LMP_ACCEPTED && extended == LMP_SIMPLE_PAIRING_NUMBER) {
                uint32_t value = g_function(pair->remote_key, pair->local_key, pair->remote_random,
                                            pair->local_random);
                lmp_emit_event(CONFIRM_REQUEST_EVENT, literals.pairing_number_fields,
                               connection->link->address, value);
                connection->step = WAIT_USER_CONFIRMATION;
            }
            break;
        case WAIT_USER_CONFIRMATION:
            confirmation(connection, opcode, extended, request);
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
                failed();
            derive_link_key(connection);
            connection->step = WAIT_CHALLENGE;
            connection->stage = LMP_CALCULATE_KEY;
            break;
    }
}
