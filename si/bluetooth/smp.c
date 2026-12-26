#include "bluetooth/smp.h"
#include "bluetooth/aes128.h"
#include "reconstruction/ram.h"
#include <string.h>

static void reverse_block(uint8_t block[16])
{
    for (unsigned i = 0; i < 8; i++) {
        uint8_t value = block[i];
        block[i] = block[15 - i];
        block[15 - i] = value;
    }
}

static void xor_block(const uint8_t first[16], const uint8_t second[16], uint8_t result[16])
{
    for (uint16_t i = 0; i < 16; i++)
        result[i] = first[i] ^ second[i];
}

static void copy_reversed(uint8_t output[16], const uint8_t input[16])
{
    for (uint16_t i = 0; i < 16; i++)
        output[i] = input[15 - i];
}

/* Bluetooth Core, Vol 3, Part H, e. HCI and SMP put the least significant
 * octet first, while the software AES interface takes network byte order. */
static int encrypt(const uint8_t key[16], const uint8_t input[16], uint8_t output[16])
{
    Aes128 context;
    uint8_t block[16];
    copy_reversed(block, key);
    if (!aes128_init(&context, block))
        return -1;
    copy_reversed(block, input);
    if (!aes128_encrypt(output, block, &context))
        return -1;
    reverse_block(output);
    return 0;
}

int smp_encrypt(const uint8_t input[16], uint8_t output[16])
{
    return encrypt(controller.smp.temporary_key, input, output);
}

/* c1 for the responder. Both seven-byte PDUs include the command code. */
int smp_confirm(const uint8_t random[16], uint8_t address_type, uint8_t confirm[16])
{
    const SmpState *state = &controller.smp;
    uint8_t first[16] = {address_type, 0};
    memcpy(first + 2, &state->request, sizeof state->request);
    memcpy(first + 9, &state->response, sizeof state->response);
    xor_block(random, first, confirm);
    if (smp_encrypt(confirm, confirm))
        return -1;

    uint8_t second[16] = {0};
    memcpy(second, controller.le_address, 6);
    memcpy(second + 6, state->address, 6);
    xor_block(confirm, second, confirm);
    return smp_encrypt(confirm, confirm);
}
