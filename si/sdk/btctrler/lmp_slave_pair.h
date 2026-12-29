#ifndef SI_LMP_SLAVE_PAIR_H
#define SI_LMP_SLAVE_PAIR_H

#include "sdk/btctrler/bulk.h"
#include "sdk/btctrler/lmp.h"
#include <stdint.h>

/* Simple pairing as its responder. */
void lmp_slave_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    const ReceivePacket *packet, const uint32_t *command);

#endif
