#ifndef SI_SDK_SSP_H
#define SI_SDK_SSP_H

#include <stddef.h>
#include <stdint.h>

/* BR/EDR Secure Simple Pairing. The caller supplies the peers in the
 * protocol order for each operation. All fields are in controller order. */
typedef struct {
    uint8_t x[24];
    uint8_t nonce[16];
    uint8_t address[6];
} SspPeer;

_Static_assert(sizeof(SspPeer) == 46 && offsetof(SspPeer, nonce) == 24 &&
                   offsetof(SspPeer, address) == 40,
               "pairing input");

void ssp_public_key(uint8_t key[48]);
int ssp_shared_secret(const uint8_t key[48], uint8_t secret[24]);
void ssp_confirm(SspPeer *first, SspPeer *second, uint8_t z, uint8_t output[16]);
uint32_t ssp_compare(SspPeer *first, SspPeer *second);
void ssp_check(SspPeer *first, SspPeer *second, uint8_t secret[24], uint8_t random[16],
               uint8_t capabilities[3], uint8_t output[16]);
void ssp_link_key(SspPeer *first, SspPeer *second, uint8_t secret[24], uint8_t output[16]);

#endif
