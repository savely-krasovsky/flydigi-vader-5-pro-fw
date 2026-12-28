#include "sdk/ssp.h"
#include "uECC.h"

_Static_assert(uECC_BYTES == sizeof local_private_key, "BR23 pairing key size");

int ssp_shared_secret(const uint8_t key[48], uint8_t secret[24])
{
    return uECC_shared_secret(key, local_private_key, secret);
}

void ssp_public_key(uint8_t key[48])
{
    uECC_compute_public_key(local_private_key, key);
}
