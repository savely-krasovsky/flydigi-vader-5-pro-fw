#ifndef SI_SDK_SSP_H
#define SI_SDK_SSP_H

#include <stdint.h>

/* Entry points of the BR23 crypto toolbox. The SDK uses writable pointers
 * for buffers whose byte order it changes during a call. */
extern void f1_function(uint8_t *u, uint8_t *v, uint8_t *x, uint8_t *z, uint8_t *out);
extern uint32_t g_function(uint8_t *u, uint8_t *v, uint8_t *x, uint8_t *y);
extern void f3_function(uint8_t *w, uint8_t *n1, uint8_t *n2, uint8_t *r, uint8_t *io, uint8_t *a1,
                        uint8_t *a2, uint8_t *out);
extern void f2_function(uint8_t *w, uint8_t *n1, uint8_t *n2, uint8_t *a1, uint8_t *a2,
                        uint8_t *out);

/* Defined in the crypto library of the SDK. */
enum { SSP_PRIVATE_KEY_BYTES = 24 };
extern const uint8_t local_private_key[SSP_PRIVATE_KEY_BYTES];

void ssp_public_key(uint8_t key[48]);
int ssp_shared_secret(const uint8_t key[48], uint8_t secret[24]);

#endif
