#ifndef SI_LMP_PIN_H
#define SI_LMP_PIN_H

#include "btctrler/bulk.h"
#include "btctrler/lmp.h"
#include <stdint.h>

void lmp_master_pin(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command);

#endif
