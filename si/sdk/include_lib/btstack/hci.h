#ifndef SI_BLUETOOTH_HCI_H
#define SI_BLUETOOTH_HCI_H

#include "btstack/bluetooth.h"

typedef void (*HciSend)(int type, const uint8_t *packet, int size);

/* The controller side sets this. Commands and ACL packets go through it. */
void hci_set_sender(HciSend send);
/* The application delivers H4 events and ACL packets to its host task. */
int h4_write(int type, const uint8_t *packet, int size);

#endif
