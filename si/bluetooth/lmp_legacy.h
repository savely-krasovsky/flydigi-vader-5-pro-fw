#ifndef SI_LMP_LEGACY_H
#define SI_LMP_LEGACY_H

#include "bluetooth/lmp.h"

extern const char lmp_block_fields[];
void lmp_combine(const uint8_t *a, const uint8_t *b, uint8_t *result);
void lmp_finish_combination(LmpConnection *connection, const uint8_t *packet);

#endif
