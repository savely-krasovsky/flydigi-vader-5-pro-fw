#ifndef SI_SMP_BLOCK_H
#define SI_SMP_BLOCK_H

#include "bluetooth/aes128.h"
#include <stdint.h>

enum { SMP_BLOCK_SIZE = 16 };

/* SMP stores the least significant octet first. The in-place and
 * separate-buffer reversals have different aliasing requirements. */
void smp_reverse_block(uint8_t block[SMP_BLOCK_SIZE]);
void smp_xor_block(const uint8_t first[SMP_BLOCK_SIZE], const uint8_t second[SMP_BLOCK_SIZE],
                   uint8_t result[SMP_BLOCK_SIZE]);
void smp_copy_reversed(uint8_t output[SMP_BLOCK_SIZE], const uint8_t input[SMP_BLOCK_SIZE]);

/* Bluetooth Core, Vol 3, Part H, e. HCI and SMP put the least significant
 * octet first, while the software AES interface takes network byte order. */
static inline int smp_encrypt_block(const uint8_t key[SMP_BLOCK_SIZE],
                                    const uint8_t input[SMP_BLOCK_SIZE],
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

#endif
