#ifndef SI_LE_LINK_COMMAND_H
#define SI_LE_LINK_COMMAND_H

#include "sdk/btctrler/le_link.h"
#include <stdint.h>

void le_queue_procedure(LeLink *link, const uint16_t *actions);
void le_start_response_timer(LeLink *link);
uint8_t le_link_control(uint16_t opcode, uint8_t *parameters);

#endif
