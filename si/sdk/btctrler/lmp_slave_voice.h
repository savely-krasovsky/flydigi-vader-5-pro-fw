#ifndef SI_LMP_SLAVE_VOICE_H
#define SI_LMP_SLAVE_VOICE_H

#include "sdk/btctrler/lmp.h"

/* The stages LMP_REMOTE_SCO and LMP_REMOTE_ESCO of the slave. */
void lmp_remote_sco(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    const ReceivePacket *packet, const uint32_t *command);
void lmp_remote_esco(LmpConnection *connection, uint8_t extended, uint8_t reason,
                     const ReceivePacket *packet, const uint32_t *command);

#endif
