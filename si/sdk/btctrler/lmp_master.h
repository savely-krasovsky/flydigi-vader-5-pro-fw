#ifndef SI_LMP_MASTER_H
#define SI_LMP_MASTER_H

#include "sdk/btctrler/bulk.h"
#include "sdk/btctrler/lmp.h"
#include <stdint.h>

int lmp_master(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command);

#endif
