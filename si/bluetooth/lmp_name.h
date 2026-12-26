#ifndef SI_LMP_NAME_H
#define SI_LMP_NAME_H

#include "bluetooth/lmp.h"

void lmp_request_name(LmpConnection *connection);
int lmp_query_name(LmpConnection *connection, ReceivePacket *packet, const LmpRequest *request);

#endif
