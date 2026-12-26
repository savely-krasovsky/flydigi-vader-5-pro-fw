#ifndef SI_BLUETOOTH_VENDOR_H
#define SI_BLUETOOTH_VENDOR_H

#include <stdint.h>

int vendor_command(uint16_t opcode, uint8_t *parameters, unsigned length);
int classic_vendor_command(uint16_t opcode, uint8_t *parameters);

void radio_fcc_parameters(const uint8_t *parameters);
int radio_random_page(const uint8_t *address, uint32_t clock);

#endif
