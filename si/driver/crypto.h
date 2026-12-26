#ifndef SI_CRYPTO_H
#define SI_CRYPTO_H

#include <stdint.h>

void aes_encrypt_block(const uint8_t key[16], const uint8_t input[16], uint8_t output[16]);
void random_bytes(uint8_t *data, unsigned length);

#endif
