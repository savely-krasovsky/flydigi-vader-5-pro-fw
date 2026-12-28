#ifndef SI_DISCOVERY_RX_H
#define SI_DISCOVERY_RX_H

#include "bluetooth/baseband.h"
#include "bluetooth/discovery.h"
#include <stdint.h>

/* rx_bit of an ID or FHS packet that starts together with its slot. */
enum { SEARCH_EDGE_US = 88 };

uint16_t discovery_sync_bit(RadioFrame *frame);
FhsInfo *discovery_read_fhs(FhsInfo *remote, const uint8_t *packet);
void discovery_accept_page(void);

#endif
