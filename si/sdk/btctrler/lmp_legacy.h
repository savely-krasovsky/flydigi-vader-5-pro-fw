#ifndef SI_LMP_LEGACY_H
#define SI_LMP_LEGACY_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

extern const char lmp_block_fields[];

void lmp_master_key(LmpConnection *connection, uint8_t opcode);
void lmp_combine(const uint8_t *a, const uint8_t *b, uint8_t *result);
void lmp_slave_combination(LmpConnection *connection, const uint8_t *data);

#endif
