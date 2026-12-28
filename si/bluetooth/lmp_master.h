#ifndef SI_LMP_MASTER_H
#define SI_LMP_MASTER_H

#include "bluetooth/bulk.h"
#include "bluetooth/lmp.h"
#include <stdint.h>

int lmp_master(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command);

#endif
