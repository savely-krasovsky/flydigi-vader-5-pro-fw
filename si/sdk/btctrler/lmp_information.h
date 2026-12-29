#ifndef SI_LMP_INFORMATION_H
#define SI_LMP_INFORMATION_H

#include "sdk/btctrler/lmp.h"

/* The requests for the name, version, features and clock of either side.
 * Returns false for any other opcode. */
bool lmp_information_command(LmpConnection *connection, uint8_t opcode, const uint8_t *payload);

#endif
