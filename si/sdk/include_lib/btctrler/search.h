#ifndef SI_SEARCH_H
#define SI_SEARCH_H

#include <stdint.h>

/* Look for a peer by a vendor page that hops at random, for at most timeout_ms. */
void radio_random_page(const uint8_t *address, uint32_t timeout_ms);

#endif
