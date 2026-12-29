#include "sdk/btstack/smp_block.h"
#include "sdk/btstack/aes128.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btstack/le_session.h"
#include <string.h>

void smp_reverse_block(uint8_t block[SMP_BLOCK_SIZE])
{
    for (unsigned i = 0; i < SMP_BLOCK_SIZE / 2; i++) {
        uint8_t value = block[i];
        block[i] = block[SMP_BLOCK_SIZE - 1 - i];
        block[SMP_BLOCK_SIZE - 1 - i] = value;
    }
}

void smp_xor_block(const uint8_t first[SMP_BLOCK_SIZE], const uint8_t second[SMP_BLOCK_SIZE],
                   uint8_t result[SMP_BLOCK_SIZE])
{
    uint16_t count = SMP_BLOCK_SIZE;
    while (count--)
        *result++ = *first++ ^ *second++;
}

void smp_copy_reversed(uint8_t output[SMP_BLOCK_SIZE], const uint8_t input[SMP_BLOCK_SIZE])
{
    uint16_t count = SMP_BLOCK_SIZE;
    input += count;
    while (count--)
        *output++ = *--input;
}

/* The function e of the Core Specification, volume 3, part H. */
static int encrypt_block(const uint8_t key[SMP_BLOCK_SIZE], const uint8_t input[SMP_BLOCK_SIZE],
                         uint8_t output[SMP_BLOCK_SIZE])
{
    Aes128 context;
    uint8_t block[SMP_BLOCK_SIZE];
    smp_copy_reversed(block, key);
    if (!aes128_init(&context, block))
        return -1;
    smp_copy_reversed(block, input);
    if (!aes128_encrypt(output, block, &context))
        return -1;
    smp_reverse_block(output);
    return 0;
}

int smp_encrypt(const uint8_t input[SMP_BLOCK_SIZE], uint8_t output[SMP_BLOCK_SIZE])
{
    return encrypt_block(le_session.smp.temporary_key, input, output);
}

/* The function c1. Both PDUs include their code. */
int smp_confirm(const uint8_t random[SMP_BLOCK_SIZE], uint8_t address_type,
                uint8_t confirm[SMP_BLOCK_SIZE])
{
    const SmpState *state = &le_session.smp;
    uint8_t first[SMP_BLOCK_SIZE];
    first[0] = address_type;
    first[1] = 0;
    memcpy(first + 2, &state->request, sizeof state->request);
    memcpy(first + 2 + sizeof state->request, &state->response, sizeof state->response);
    smp_xor_block(random, first, confirm);
    int result = smp_encrypt(confirm, confirm);
    if (result)
        return result;

    uint8_t second[SMP_BLOCK_SIZE];
    memcpy(second, le_session.address, BT_ADDRESS_BYTES);
    memcpy(second + BT_ADDRESS_BYTES, state->address, BT_ADDRESS_BYTES);
    memset(second + 2 * BT_ADDRESS_BYTES, 0, sizeof second - 2 * BT_ADDRESS_BYTES);
    smp_xor_block(confirm, second, confirm);
    return smp_encrypt(confirm, confirm);
}
