#ifndef SI_SMP_BLOCK_H
#define SI_SMP_BLOCK_H

#include <stdint.h>

enum { SMP_BLOCK_SIZE = 16 };

/* SMP stores the least significant octet first. The in-place and
 * separate-buffer reversals have different aliasing requirements. */
void smp_reverse_block(uint8_t block[SMP_BLOCK_SIZE]);
void smp_xor_block(const uint8_t first[SMP_BLOCK_SIZE], const uint8_t second[SMP_BLOCK_SIZE],
                   uint8_t result[SMP_BLOCK_SIZE]);
void smp_copy_reversed(uint8_t output[SMP_BLOCK_SIZE], const uint8_t input[SMP_BLOCK_SIZE]);

#endif
