#ifndef SI_LMP_PAIR_ROLE_H
#define SI_LMP_PAIR_ROLE_H

#include "bluetooth/bulk.h"
#include "bluetooth/lmp.h"
#include <stdint.h>

int lmp_master_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command);

void lmp_slave_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command);

#endif
