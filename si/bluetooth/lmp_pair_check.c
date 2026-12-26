#include "bluetooth/lmp_pair.h"
#include "reconstruction/literals.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_legacy.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/transport.h"
#include "sdk/ssp.h"
#include <string.h>

void lmp_local_check(LmpConnection *connection, uint8_t output[16])
{
    struct PairingState *pair = connection->pairing;
    uint8_t random[16] = {0};
    uint8_t io[] = {pair->local_capability, pair->local_oob, pair->local_authentication};
    if (pair->protocol == PAIR_PASSKEY)
        memcpy(random, &pair->passkey, sizeof pair->passkey);
    f3_function(pair->shared_key, pair->local_random, pair->remote_random, random, io,
                hci_info.address, connection->link->address, output);
}

void lmp_accept_check(LmpConnection *connection)
{
    uint8_t check[16];
    lmp_local_check(connection, check);
    lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_DHKEY_CHECK >> 1);
    lmp_response(connection, lmp_block_fields, LMP_DHKEY_CHECK, check);
}

bool lmp_verify_check(LmpConnection *connection, const uint8_t *payload)
{
    struct PairingState *pair = connection->pairing;
    uint8_t received[16], expected[16], random[16] = {0};
    memcpy(received, payload, sizeof received);
    uint8_t io[] = {pair->remote_capability, pair->remote_oob, pair->remote_authentication};
    if (pair->protocol == PAIR_PASSKEY)
        memcpy(random, &pair->passkey, sizeof pair->passkey);
    f3_function(pair->shared_key, pair->remote_random, pair->local_random, random, io,
                connection->link->address, hci_info.address, expected);
    connection->encryption_flags |= MODE_REQUESTED;
    return memcmp(received, expected, sizeof received) == 0;
}

void lmp_request_check(LmpConnection *connection)
{
    uint8_t check[16];
    lmp_local_check(connection, check);
    lmp_request(connection, lmp_block_fields, LMP_DHKEY_CHECK, check);
}

static uint8_t passkey_round(const struct PairingState *pair)
{
    return 0x80 | ((pair->passkey >> pair->passkey_bit) & 1);
}

enum PairingAction lmp_verify_number(LmpConnection *connection)
{
    struct PairingState *pair = connection->pairing;
    uint8_t expected[16], z = 0;
    if (pair->protocol == PAIR_PASSKEY) {
        z = passkey_round(pair);
        ++pair->passkey_bit;
    }
    f1_function(pair->remote_key, pair->local_key, pair->remote_random, &z, expected);
    if (memcmp(expected, pair->remote_commitment, sizeof expected)) {
        lmp_response(connection, literals.ll_vendor_fields, LMP_REJECTED,
                     LMP_SIMPLE_PAIRING_NUMBER >> 1, 5);
        return PAIR_REJECT;
    }

    lmp_response(connection, literals.opcode_reason, LMP_ACCEPTED, LMP_SIMPLE_PAIRING_NUMBER >> 1);
    if (pair->protocol != PAIR_PASSKEY) {
        uint32_t number =
            g_function(pair->local_key, pair->remote_key, pair->local_random, pair->remote_random);
        lmp_emit_event(51, literals.pairing_number_fields, connection->link->address, number);
        return PAIR_ASK_USER;
    }

    if (pair->passkey_bit >= 20) {
        pair->passkey_bit = 0;
        lmp_request_check(connection);
        return PAIR_CHECK;
    }
    z = passkey_round(pair);
    lmp_random(pair->local_random);
    f1_function(pair->local_key, pair->remote_key, pair->local_random, &z, pair->local_commitment);
    lmp_response(connection, lmp_block_fields, LMP_SIMPLE_PAIRING_CONFIRM, pair->local_commitment);
    return PAIR_NEXT_ROUND;
}
