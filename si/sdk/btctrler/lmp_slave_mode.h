#ifndef SI_LMP_SLAVE_MODE_H
#define SI_LMP_SLAVE_MODE_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

int lmp_slave_encrypt(LmpConnection *connection, uint8_t opcode, uint8_t extended);

#endif
