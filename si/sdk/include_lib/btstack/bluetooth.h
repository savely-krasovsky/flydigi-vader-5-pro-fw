#ifndef SI_BTSTACK_BLUETOOTH_H
#define SI_BTSTACK_BLUETOOTH_H

#include <stdint.h>

enum { HCI_COMMAND_DATA_PACKET = 1, HCI_ACL_DATA_PACKET = 2, HCI_EVENT_PACKET = 4 };

typedef struct {
    uint16_t opcode;
    const char *format;
} hci_cmd_t;

#endif
