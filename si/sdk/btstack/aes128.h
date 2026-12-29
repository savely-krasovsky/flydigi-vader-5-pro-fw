#ifndef SI_AES128_H
#define SI_AES128_H

#include <stdbool.h>
#include <stdint.h>

/* The host implements FIPS 197 in software, independently of the
 * controller's single-block and CCM peripherals. */
enum { AES128_ROUNDS = 10, AES128_WORDS = 4 * (AES128_ROUNDS + 1) };

typedef struct {
    uint32_t words[AES128_WORDS];
} Aes128;

_Static_assert(sizeof(Aes128) == 176, "AES-128 expanded key");

bool aes128_init(Aes128 *context, const uint8_t key[16]);
bool aes128_encrypt(uint8_t output[16], const uint8_t input[16], const Aes128 *context);

#endif
