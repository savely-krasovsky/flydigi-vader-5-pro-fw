#ifndef SI_LE_LENGTH_H
#define SI_LE_LENGTH_H

#include "sdk/btctrler/le_link.h"

/* The host writes the suggested pair. The initial pair, which new connections
 * get, is made of it at the start of the link layer. */
extern uint16_t le_suggested_tx_octets, le_suggested_tx_time;
extern uint16_t le_initial_tx_octets, le_initial_tx_time;
void le_negotiate_length(LeLink *link);
void le_length_changed(LeLink *link);

#endif
