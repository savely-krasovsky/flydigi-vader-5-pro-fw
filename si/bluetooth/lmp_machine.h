#ifndef SI_LMP_MACHINE_H
#define SI_LMP_MACHINE_H

#include "bluetooth/lmp.h"

int lmp_master(LmpConnection *connection, ReceivePacket *packet, const LmpRequest *request);
int lmp_slave(LmpConnection *connection, ReceivePacket *packet, const LmpRequest *request);
void lmp_decode(LmpConnection *connection, ReceivePacket *packet, uint8_t *opcode,
                uint8_t *extended, uint8_t *reason);
void lmp_start_encryption(LmpConnection *connection);

#endif
