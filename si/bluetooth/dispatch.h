#ifndef SI_BLUETOOTH_DISPATCH_H
#define SI_BLUETOOTH_DISPATCH_H

#include "bluetooth/worker.h"

void controller_process(Worker *worker);

/* HCI group handlers return zero for an unsupported command. */
int classic_link_control(uint16_t opcode, uint8_t *parameters);
int classic_link_policy(uint16_t opcode, uint8_t *parameters);
int classic_baseband_command(uint16_t opcode, uint8_t *parameters);
void classic_reset(void);
int le_link_control(uint16_t opcode, uint8_t *parameters);
int le_command(uint16_t opcode, uint8_t *parameters, unsigned length);
void le_reset(void);

#endif
