#include "bluetooth/lmp_pair.h"
#include "reconstruction/catalog.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/lmp_opcode.h"
#include "sdk/ssp.h"
#include <string.h>

enum { PEER_CHECK_RECEIVED = 1u << 13 };

void lmp_local_check(LmpConnection *connection, uint8_t output[16])
{
    uint8_t io[3];
    uint8_t random[16] = {0};
    struct PairingState *pair = connection->pairing;
    io[0] = pair->local_capability;
    io[1] = pair->local_oob;
    io[2] = pair->local_authentication;
    if (pair->protocol == PAIR_PASSKEY)
        memcpy(random, &pair->passkey, sizeof pair->passkey);
    pair = connection->pairing;
    f3_function(pair->shared_key, pair->local_random, pair->remote_random, random, io,
                hci_info.address, connection->link->address, output);
}

void lmp_accept_check(LmpConnection *connection)
{
    uint8_t check[16];
    lmp_local_check(connection, check);
    lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED, LMP_DHKEY_CHECK >> 1);
    lmp_response(connection, catalog.lmp_block_fields, LMP_DHKEY_CHECK, check);
}

bool lmp_verify_check(LmpConnection *connection, const uint8_t *payload)
{
    uint8_t received[16], random[16] = {0};
    memcpy(received, payload, sizeof received);
    struct PairingState *pair = connection->pairing;
    uint8_t io[] = {pair->remote_capability, pair->remote_oob, pair->remote_authentication};
    if (pair->protocol == PAIR_PASSKEY)
        memcpy(random, &pair->passkey, sizeof pair->passkey);
    uint8_t expected[16];
    pair = connection->pairing;
    f3_function(pair->shared_key, pair->remote_random, pair->local_random, random, io,
                connection->link->address, hci_info.address, expected);
    connection->encryption_status |= PEER_CHECK_RECEIVED;
    return memcmp(received, expected, sizeof received) == 0;
}
