#include "sdk/ssp.h"
#include "uECC.h"

/* The BR23 controller archive supplies the standard pairing parameter. */
extern const uint8_t local_private_key[24];
_Static_assert(uECC_BYTES == sizeof local_private_key, "BR23 pairing key size");

/* The order of the two callers determines the order in which LTO emits
 * their local helpers. Keep both entries with the library so the R3
 * assembler can shorten calls within reach. */
#pragma code_seg(".text.vli_curve")

int ssp_shared_secret(const uint8_t key[48], uint8_t secret[24])
{
    return uECC_shared_secret(key, local_private_key, secret);
}

void ssp_public_key(uint8_t key[48])
{
    uECC_compute_public_key(local_private_key, key);
}
