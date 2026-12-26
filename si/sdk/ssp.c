#include "sdk/ssp.h"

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
