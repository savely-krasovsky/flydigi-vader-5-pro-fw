#ifndef SI_LMP_VENDOR_H
#define SI_LMP_VENDOR_H

#include "sdk/btctrler/lmp.h"

/* The payload follows the escape octet and the vendor opcode. An answer to a
 * request of this side stores the number of that request in reason. */
void lmp_vendor_command(LmpConnection *connection, uint8_t opcode, const uint8_t *payload,
                        uint8_t *reason);
void lmp_special_request(LmpConnection *connection, const uint8_t *packet);

#endif
