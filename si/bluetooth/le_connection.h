#ifndef SI_LE_CONNECTION_H
#define SI_LE_CONNECTION_H

#include "bluetooth/le_link.h"
#include <stdint.h>

struct LeReceive;

int le_adv_disable(void);

void le_connection_complete(LeLink *link, uint8_t status);

void le_peripheral_connected(LeLink *link, struct LeReceive *packet);

#endif
