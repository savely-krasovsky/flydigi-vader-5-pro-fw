#ifndef SI_BLUETOOTH_DISPATCH_H
#define SI_BLUETOOTH_DISPATCH_H

#include "bluetooth/transport.h"
#include "bluetooth/worker.h"

void controller_process(Worker *worker);

enum { COMMAND_STATUS_EVENT = 15, HCI_COMMAND_CREDITS = 1 };
#define HCI_COMMAND_STATUS(opcode, status)                                                         \
    hci_event(COMMAND_STATUS_EVENT, "112", (status), HCI_COMMAND_CREDITS, (opcode))

/* HCI group handlers return zero for an unsupported command. */
int classic_baseband_command(uint16_t opcode, uint8_t *parameters);
void classic_reset(void);

#endif
