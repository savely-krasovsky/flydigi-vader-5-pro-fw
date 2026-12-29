#include "sdk/btstack/le_bonding.h"
#include "sdk/btstack/aes128.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/bond_store.h"
#include "sdk/btstack/le_session.h"
#include "sdk/btstack/smp.h"
#include "sdk/btstack/smp_block.h"
#include "sdk/btstack/smp_packets.h"
#include "kernel/task.h"
#include <stdbool.h>
#include <string.h>

/* A resolvable private address is a random part and a hash of it with the
 * identity key of the peer, each of three octets. The key and the address have
 * the most significant octet first here. */
static bool address_matches(const uint8_t address[BT_ADDRESS_BYTES],
                            const uint8_t key[SMP_BLOCK_SIZE])
{
    enum { PART = BT_ADDRESS_BYTES / 2, PADDING = SMP_BLOCK_SIZE - PART };
    Aes128 aes;
    uint8_t block[SMP_BLOCK_SIZE];
    uint8_t hash[SMP_BLOCK_SIZE];

    memset(block, 0, sizeof block);
    for (unsigned i = 0; i < PART; i++) {
        block[PADDING + i] = address[i];
        hash[PADDING + i] = 0;
    }
    if (aes128_init(&aes, key))
        aes128_encrypt(hash, block, &aes);
    return !memcmp(address + PART, hash + PADDING, PART);
}

void le_bonding_select(void)
{
    for (unsigned i = 0;; ++i) {
        const uint8_t *identity = le_bond_identity(i);
        if (!identity)
            return;
        uint8_t key[SMP_BLOCK_SIZE];
        smp_copy_reversed(key, identity);
        /* The address can change while an earlier peer is checked. */
        uint8_t address[BT_ADDRESS_BYTES];
        const uint8_t *current = le_bond_address();
        for (unsigned j = 0; j < sizeof address; ++j)
            address[j] = current[j];
        if (!address_matches(address, key))
            continue;

        uint8_t matched[SMP_BLOCK_SIZE];
        smp_copy_reversed(matched, key);
        le_bond_restore(i, matched, le_session.local_key);
        return;
    }
}

static void send_key(uint8_t reply[SHORT_REPLY], const uint8_t *form, unsigned size,
                     const uint8_t *value)
{
    smp_send(reply, form, size, value);
    task_delay(1);
}

void le_bonding_distribute(void)
{
    enum { PUBLIC_IDENTITY = 0 };
    le_bond_created(le_session.local_key);

    /* The same key serves for encryption and as the identity. The central
     * identification has a diversifier of zero and, as its random number, the
     * first octets of the key. */
    uint8_t reply[SHORT_REPLY];
    send_key(reply, smp_encryption_reply, sizeof smp_encryption_reply, le_session.local_key);

    uint8_t identification[sizeof smp_central_reply - SMP_VALUE] = {0};
    for (unsigned i = 2; i < sizeof identification; ++i)
        identification[i] = le_session.local_key[i - 2];
    send_key(reply, smp_central_reply, sizeof smp_central_reply, identification);

    send_key(reply, smp_identity_reply, sizeof smp_identity_reply, le_session.local_key);

    uint8_t address[sizeof smp_address_reply - SMP_VALUE];
    address[0] = PUBLIC_IDENTITY;
    for (unsigned i = 1; i < sizeof address; ++i)
        address[i] = le_session.address[i - 1];
    send_key(reply, smp_address_reply, sizeof smp_address_reply, address);
}
