#ifndef SI_LE_RECEIVE_H
#define SI_LE_RECEIVE_H

#include "bluetooth/le_link.h"

void le_packet(LeLink *link, struct LeReceive *packet);

#endif
