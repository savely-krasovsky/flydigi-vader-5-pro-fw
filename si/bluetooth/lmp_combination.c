#include "bluetooth/lmp_slave.h"
#include "reconstruction/catalog.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_legacy.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "sdk/classic.h"

void lmp_combine(const uint8_t *a, const uint8_t *b, uint8_t *result)
{
    for (unsigned i = 0; i < 16; ++i)
        result[i] = a[i] ^ b[i];
}

void lmp_slave_combination(LmpConnection *connection, const uint8_t *data)
{
    uint8_t peer_part[16], local_part[16];
    uint8_t peer_random[16], random[16];
    lmp_random(random);
    lmp_combine(random, connection->cipher->initial, connection->cipher->peer);
    lmp_response(connection, catalog.lmp_block_fields, LMP_COMB_KEY, connection->cipher->peer);
    lmp_combine(data, connection->cipher->initial, peer_random);
    function_E21(connection->link->address, peer_random, peer_part);
    function_E21(hci_info.address, random, local_part);
    lmp_combine(local_part, peer_part, connection->link_key);
}
