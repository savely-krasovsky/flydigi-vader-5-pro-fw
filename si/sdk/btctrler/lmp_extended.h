#ifndef SI_LMP_EXTENDED_H
#define SI_LMP_EXTENDED_H

#include "sdk/btctrler/lmp.h"

/* The payload follows the escape octet and the extended opcode. An answer to a
 * request of this side stores the number of that request in reason. */
void lmp_extended_command(LmpConnection *connection, uint8_t opcode, const uint8_t *payload,
                          uint8_t *reason);

#endif
