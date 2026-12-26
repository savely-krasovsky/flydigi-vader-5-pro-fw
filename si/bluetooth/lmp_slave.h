#ifndef SI_LMP_SLAVE_H
#define SI_LMP_SLAVE_H

#include "bluetooth/lmp.h"

int lmp_slave_key(LmpConnection *connection, uint8_t opcode, const LmpRequest *request);
void lmp_slave_initial(LmpConnection *connection, const uint8_t *pin, uint8_t length);
void lmp_slave_combination(LmpConnection *connection, const uint8_t *data);
void lmp_slave_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const LmpRequest *request);
void lmp_calculate_key(LmpConnection *connection, uint8_t opcode);
int lmp_slave_encrypt(LmpConnection *connection, uint8_t opcode, uint8_t extended);

#endif
