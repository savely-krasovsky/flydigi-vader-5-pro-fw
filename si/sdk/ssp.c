#include "sdk/ssp.h"

/* Entry points of the BR23 crypto toolbox. The SDK uses writable pointers
 * for buffers whose byte order it changes during a call. */
extern void f1_function(uint8_t *u, uint8_t *v, uint8_t *x, uint8_t *z, uint8_t *out);
extern uint32_t g_function(uint8_t *u, uint8_t *v, uint8_t *x, uint8_t *y);
extern void f3_function(uint8_t *w, uint8_t *n1, uint8_t *n2, uint8_t *r, uint8_t *io, uint8_t *a1,
                        uint8_t *a2, uint8_t *out);
extern void f2_function(uint8_t *w, uint8_t *n1, uint8_t *n2, uint8_t *a1, uint8_t *a2,
                        uint8_t *out);

void ssp_confirm(SspPeer *first, SspPeer *second, uint8_t z, uint8_t output[16])
{
    f1_function(first->x, second->x, first->nonce, &z, output);
}

uint32_t ssp_compare(SspPeer *first, SspPeer *second)
{
    return g_function(first->x, second->x, first->nonce, second->nonce);
}

void ssp_check(SspPeer *first, SspPeer *second, uint8_t secret[24], uint8_t random[16],
               uint8_t capabilities[3], uint8_t output[16])
{
    f3_function(secret, first->nonce, second->nonce, random, capabilities, first->address,
                second->address, output);
}

void ssp_link_key(SspPeer *first, SspPeer *second, uint8_t secret[24], uint8_t output[16])
{
    f2_function(secret, first->nonce, second->nonce, first->address, second->address, output);
}
