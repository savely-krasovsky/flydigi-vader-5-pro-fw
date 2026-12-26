#ifndef SI_LE_COMMAND_H
#define SI_LE_COMMAND_H

#include <stdint.h>

int le_command(uint16_t opcode, uint8_t *parameters, unsigned length);

#endif
