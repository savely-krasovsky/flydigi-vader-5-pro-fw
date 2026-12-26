#ifndef SI_LE_COMMAND_H
#define SI_LE_COMMAND_H

#include <stdint.h>

void le_message(const uint32_t *message);
void le_hold_connection(unsigned handle);
int le_command(uint16_t opcode, uint8_t *parameters, unsigned length);

#endif
