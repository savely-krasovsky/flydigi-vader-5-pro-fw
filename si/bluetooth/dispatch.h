#ifndef SI_BLUETOOTH_DISPATCH_H
#define SI_BLUETOOTH_DISPATCH_H

#include "bluetooth/worker.h"

void controller_process(Worker *worker);
void hci_command_status(uint16_t opcode, int status);

/* HCI group handlers return zero for an unsupported command. */
int classic_baseband_command(uint16_t opcode, uint8_t *parameters);
void classic_reset(void);

#endif
