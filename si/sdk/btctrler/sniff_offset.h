#ifndef SI_SNIFF_OFFSET_H
#define SI_SNIFF_OFFSET_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

uint16_t sniff_next(LmpConnection *connection);
uint16_t sniff_separation(LmpConnection *first, LmpConnection *second);
void sniff_peer_request(LmpConnection *connection, const uint8_t *parameters);

#endif
