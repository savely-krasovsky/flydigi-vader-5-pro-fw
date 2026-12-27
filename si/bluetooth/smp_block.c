#include "bluetooth/smp_block.h"
#include "bluetooth/aes128.h"
#include "bluetooth/smp.h"
#include "reconstruction/ram.h"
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

/* Bluetooth Core, Vol 3, Part H, e. HCI and SMP put the least significant
 * octet first, while the software AES interface takes network byte order. */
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
    return encrypt_block(controller.smp.temporary_key, input, output);
}

/* c1 for the responder. Both seven-byte PDUs include the command code. */
int smp_confirm(const uint8_t random[SMP_BLOCK_SIZE], uint8_t address_type,
                uint8_t confirm[SMP_BLOCK_SIZE])
{
    const SmpState *state = &controller.smp;
    uint8_t first[SMP_BLOCK_SIZE];
    first[0] = address_type;
    first[1] = 0;
    memcpy(first + 2, &state->request, sizeof state->request);
    memcpy(first + 9, &state->response, sizeof state->response);
    smp_xor_block(random, first, confirm);
    int result = smp_encrypt(confirm, confirm);
    if (result)
        return result;

    uint8_t second[SMP_BLOCK_SIZE];
    memcpy(second, controller.le_address, 6);
    memcpy(second + 6, state->address, 6);
    memset(second + 12, 0, 4);
    smp_xor_block(confirm, second, confirm);
    return smp_encrypt(confirm, confirm);
}
