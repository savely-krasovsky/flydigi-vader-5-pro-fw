#ifndef SI_LE_COMMAND_H
#define SI_LE_COMMAND_H

#include <stdint.h>

int le_command(uint16_t opcode, uint8_t *parameters, unsigned length);
uint8_t le_adv_parameters(const uint8_t *parameters);
void le_adv_data(const uint8_t *parameters);
void le_scan_response(const uint8_t *parameters);
uint8_t le_adv_enable(void);
uint8_t le_adv_disable(void);

#endif
