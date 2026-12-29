#ifndef SI_LMP_SLAVE_H
#define SI_LMP_SLAVE_H

#include "sdk/btctrler/lmp.h"

int lmp_slave(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command);
void lmp_slave_initial(LmpConnection *connection, const uint8_t *pin, uint8_t length);
void lmp_calculate_key(LmpConnection *connection, uint8_t opcode);

#endif
