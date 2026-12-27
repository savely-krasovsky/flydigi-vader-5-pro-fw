#include "bluetooth/lmp_pair.h"
#include "reconstruction/catalog.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/transport.h"
#include "sdk/ssp.h"
#include <string.h>

enum { USER_CONFIRMATION_REQUEST = 51, PASSKEY_ROUNDS = 20, AUTHENTICATION_FAILURE = 5 };

void lmp_request_check(LmpConnection *connection)
{
    uint8_t check[16];
    lmp_local_check(connection, check);
    lmp_request(connection, catalog.lmp_block_fields, LMP_DHKEY_CHECK, check);
}

static uint8_t passkey_round(const struct PairingState *pair)
{
    return pair->passkey & (1u << pair->passkey_bit) ? 0x81 : 0x80;
}

enum PairingAction lmp_verify_number(LmpConnection *connection)
{
    uint8_t confirm_bit, expected[16];
    struct PairingState *pair = connection->pairing;
    if (pair->protocol == PAIR_PASSKEY) {
        confirm_bit = passkey_round(pair);
        ++pair->passkey_bit;
    } else {
        confirm_bit = 0;
    }
    f1_function(pair->remote_key, pair->local_key, pair->remote_random, &confirm_bit, expected);
    if (memcmp(expected, connection->pairing->remote_commitment, sizeof expected)) {
        lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED,
                     LMP_SIMPLE_PAIRING_NUMBER >> 1, AUTHENTICATION_FAILURE);
        return PAIR_REJECT;
    }

    lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED,
                 LMP_SIMPLE_PAIRING_NUMBER >> 1);
    pair = connection->pairing;
    if (pair->protocol != PAIR_PASSKEY) {
        uint32_t number =
            g_function(pair->local_key, pair->remote_key, pair->local_random, pair->remote_random);
        lmp_emit_event(USER_CONFIRMATION_REQUEST, catalog.literals.pairing_number_fields,
                       connection->link->address, number);
        return PAIR_ASK_USER;
    }

    if (pair->passkey_bit >= PASSKEY_ROUNDS) {
        pair->passkey_bit = 0;
        lmp_request_check(connection);
        return PAIR_CHECK;
    }
    confirm_bit = passkey_round(pair);
    lmp_random(pair->local_random);
    pair = connection->pairing;
    f1_function(pair->local_key, pair->remote_key, pair->local_random, &confirm_bit,
                pair->local_commitment);
    lmp_response(connection, catalog.lmp_block_fields, LMP_SIMPLE_PAIRING_CONFIRM,
                 connection->pairing->local_commitment);
    return PAIR_NEXT_ROUND;
}
