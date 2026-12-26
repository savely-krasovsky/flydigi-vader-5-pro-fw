#ifndef SI_BLUETOOTH_HCI_H
#define SI_BLUETOOTH_HCI_H

#include <stddef.h>
#include <stdint.h>

enum { HCI_COMMAND = 1, HCI_ACL = 2, HCI_EVENT = 4 };
typedef void (*HciSend)(unsigned type, const uint8_t *packet, unsigned size);

typedef struct {
    uint16_t opcode;
    const char *format;
} HciCommand;

_Static_assert(sizeof(HciCommand) == 8 && offsetof(HciCommand, format) == 4, "HCI command");

void hci_set_sender(HciSend send);
void hci_send_acl(const uint8_t *data, unsigned size);
unsigned hci_command(const HciCommand *command, ...);
unsigned bluetooth_connect(void);
unsigned bluetooth_disconnect(void);

#endif
