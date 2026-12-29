#ifndef SI_BLUETOOTH_HCI_H
#define SI_BLUETOOTH_HCI_H

#include <stddef.h>
#include <stdint.h>

enum { HCI_COMMAND = 1, HCI_ACL = 2, HCI_EVENT = 4 };
typedef void (*HciSend)(int type, const uint8_t *packet, int size);

typedef struct {
    uint16_t opcode;
    const char *format;
} HciCommand;

_Static_assert(sizeof(HciCommand) == 8 && offsetof(HciCommand, format) == 4, "HCI command");

/* The controller side sets this. Commands and ACL packets go through it. */
void hci_set_sender(HciSend send);
/* The controller delivers H4 events and ACL packets to the host task. */
int h4_write(unsigned type, const uint8_t *packet, unsigned size);
/* The packet begins with the handle, without its H4 type. */
void hci_send_acl(const uint8_t *data, uint16_t size);
/* The format has a letter for each argument:
 * 1 to 4   an integer of that many bytes
 * H        a connection handle
 * B        an address, which goes out reversed
 * D, P, E  a block of 8, 16 or 240 bytes
 * N        a string, padded to 248 bytes
 * L        the size of the next block, which itself is not sent
 * Y        the same, but sent
 * V, Z     a block of that size
 * X        a block of that many words
 * Pointers are const uint8_t *, for N const char *. */
unsigned hci_command(const HciCommand *command, ...);
unsigned bluetooth_connect(void);
unsigned bluetooth_disconnect(void);

#endif
