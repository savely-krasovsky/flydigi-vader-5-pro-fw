#ifndef SI_LMP_NAME_H
#define SI_LMP_NAME_H

#include "sdk/btctrler/lmp.h"

void lmp_request_name(LmpConnection *connection);
int lmp_query_name(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command);

#endif
