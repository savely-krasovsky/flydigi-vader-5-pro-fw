#ifndef SI_SMP_BLOCK_H
#define SI_SMP_BLOCK_H

#include <stdint.h>

enum { SMP_BLOCK_SIZE = 16 };

/* SMP has the least significant octet first and AES the most significant. */
void smp_reverse_block(uint8_t block[SMP_BLOCK_SIZE]);
void smp_xor_block(const uint8_t first[SMP_BLOCK_SIZE], const uint8_t second[SMP_BLOCK_SIZE],
                   uint8_t result[SMP_BLOCK_SIZE]);
void smp_copy_reversed(uint8_t output[SMP_BLOCK_SIZE], const uint8_t input[SMP_BLOCK_SIZE]);

/* Encrypt with the temporary key of the pairing. Both return 0 on success. */
int smp_encrypt(const uint8_t input[SMP_BLOCK_SIZE], uint8_t output[SMP_BLOCK_SIZE]);
/* The confirm value for a random number of either side. */
int smp_confirm(const uint8_t random[SMP_BLOCK_SIZE], uint8_t address_type,
                uint8_t confirm[SMP_BLOCK_SIZE]);

#endif
