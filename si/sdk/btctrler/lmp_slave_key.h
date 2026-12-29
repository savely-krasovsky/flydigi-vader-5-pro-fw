#ifndef SI_LMP_SLAVE_KEY_H
#define SI_LMP_SLAVE_KEY_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

void lmp_cipher_close(LmpConnection *connection);

int lmp_slave_key(LmpConnection *connection, uint8_t opcode, const uint32_t *command);

#endif
