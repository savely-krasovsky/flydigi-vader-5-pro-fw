#ifndef SI_BLUETOOTH_HCI_H
#define SI_BLUETOOTH_HCI_H

#include <stddef.h>
#include <stdint.h>

/* Unlike the byte-sized Classic handle the LE handle can be passed as
 * a two-byte aggregate to the controller command interface. */
typedef struct {
    uint16_t value;
} LeHandle;

_Static_assert(sizeof(LeHandle) == 2 && offsetof(LeHandle, value) == 0, "LE handle ABI");

enum { HCI_COMMAND = 1, HCI_ACL = 2, HCI_EVENT = 4 };
typedef void (*HciSend)(int type, const uint8_t *packet, int size);

typedef struct {
    uint16_t opcode;
    const char *format;
} HciCommand;

_Static_assert(sizeof(HciCommand) == 8 && offsetof(HciCommand, format) == 4, "HCI command");

void hci_set_sender(HciSend send);
void hci_send_acl(const uint8_t *data, uint16_t size);
/* Variadic arguments receive no implicit pointer qualification. B takes
 * a six-byte address and P a 16-byte block, both as const uint8_t *.
 * L or Y supplies the count for subsequent V, X or Z fields. X converts
 * that count from words to bytes. */
unsigned hci_command(const HciCommand *command, ...);
unsigned bluetooth_connect(void);
unsigned bluetooth_disconnect(void);

#endif
