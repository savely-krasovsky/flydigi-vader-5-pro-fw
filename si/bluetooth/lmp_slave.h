#ifndef SI_LMP_SLAVE_H
#define SI_LMP_SLAVE_H

#include "bluetooth/lmp.h"

void lmp_slave_initial(LmpConnection *connection, const uint8_t *pin, uint8_t length);
void lmp_calculate_key(LmpConnection *connection, uint8_t opcode);

#endif
