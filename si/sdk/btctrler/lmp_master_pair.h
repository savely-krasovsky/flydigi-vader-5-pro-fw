#ifndef SI_LMP_MASTER_PAIR_H
#define SI_LMP_MASTER_PAIR_H

#include "sdk/btctrler/bulk.h"
#include "sdk/btctrler/lmp.h"
#include <stdint.h>

/* Simple pairing as its initiator. Returns 1 when the link key is ready and the
 * role machine can go on at once. */
int lmp_master_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    const ReceivePacket *packet, const uint32_t *command);

#endif
