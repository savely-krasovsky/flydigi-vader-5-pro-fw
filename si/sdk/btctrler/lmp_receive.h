#ifndef SI_LMP_RECEIVE_H
#define SI_LMP_RECEIVE_H

#include "sdk/btctrler/lmp.h"

/* Carries out what the packet asks for and stores what the role machines need
 * to know of it. An Accepted or Rejected PDU stores the opcode of the request in
 * extended, the extended ones store it in reason. */
void lmp_decode(LmpConnection *connection, ReceivePacket *packet, uint8_t *opcode,
                uint8_t *extended, uint8_t *reason);
void lmp_connection_request(RadioLink *link, uint8_t link_type);
void lmp_power_increase(LmpConnection *connection);
void lmp_report_key_sizes(LmpConnection *connection);

#endif
