#ifndef SI_LE_DISCONNECT_H
#define SI_LE_DISCONNECT_H

#include "sdk/btctrler/le_link.h"

void le_disconnect_complete(unsigned handle, uint8_t reason);
void le_disconnected(LeLink *link, uint8_t reason);
void le_connection_failed(LeLink *link);

#endif
