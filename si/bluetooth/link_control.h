#ifndef SI_BLUETOOTH_LINK_CONTROL_H
#define SI_BLUETOOTH_LINK_CONTROL_H

#include "bluetooth/lmp.h"

int classic_link_control(uint16_t opcode, uint8_t *parameters);
void lmp_address_request(const uint8_t *address, const LmpRequest *request);
void lmp_handle_request(const uint8_t *parameters, const LmpRequest *request);

#endif
