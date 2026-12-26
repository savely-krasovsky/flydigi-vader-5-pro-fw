#include "sdk/ssp.h"

/* The BR23 controller archive supplies the standard pairing parameter. */
struct uECC_Curve_t;
extern const uint8_t local_private_key[24];
extern const struct uECC_Curve_t *uECC_secp192r1(void);
extern int uECC_shared_secret(const uint8_t *public_key, const uint8_t *private_key,
                              uint8_t *secret, const struct uECC_Curve_t *curve);
extern int uECC_compute_public_key(const uint8_t *private_key, uint8_t *public_key,
                                   const struct uECC_Curve_t *curve);

void ssp_public_key(uint8_t key[48])
{
    uECC_compute_public_key(local_private_key, key, uECC_secp192r1());
}

int ssp_shared_secret(const uint8_t key[48], uint8_t secret[24])
{
    return uECC_shared_secret(key, local_private_key, secret, uECC_secp192r1());
}
