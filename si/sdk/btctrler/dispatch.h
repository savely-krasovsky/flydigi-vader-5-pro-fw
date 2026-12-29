#ifndef SI_BLUETOOTH_DISPATCH_H
#define SI_BLUETOOTH_DISPATCH_H

#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/transport.h"
#include "sdk/btctrler/worker.h"

void controller_process(Worker *worker);

/* How many commands the host may send after this one. */
enum { HCI_COMMAND_CREDITS = 1 };
#define HCI_COMMAND_STATUS(opcode, status)                                                         \
    hci_event(HCI_EVENT_COMMAND_STATUS, "112", (status), HCI_COMMAND_CREDITS, (opcode))

/* Returns zero for an unsupported command. */
int classic_baseband_command(uint16_t opcode, uint8_t *parameters);

#endif
