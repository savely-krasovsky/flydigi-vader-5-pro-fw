#ifndef SI_LE_PDU_H
#define SI_LE_PDU_H

#include "bluetooth/le_procedure.h"

void le_control_pdu(LeLink *link, unsigned opcode, const char *format, ...);
void le_run_procedure(LeLink *link, const struct LeReceive *packet);
void le_queue_procedure(LeLink *link, const uint16_t *actions);

#endif
