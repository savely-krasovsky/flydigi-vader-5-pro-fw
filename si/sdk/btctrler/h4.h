#ifndef SI_BTCTRLER_H4_H
#define SI_BTCTRLER_H4_H

#include "include_lib/btctrler/hci_transport.h"
#include "include_lib/btstack/hci.h"
#include <stddef.h>

_Static_assert(sizeof(hci_transport_t) == 40 &&
                   offsetof(hci_transport_t, register_packet_handler) == 16 &&
                   offsetof(hci_transport_t, send_packet) == 24,
               "HCI transport callbacks");
_Static_assert(_Generic(((hci_transport_t *)0)->send_packet,
                   int (*)(int, const uint8_t *, int): 1,
                   default: 0),
               "HCI packet sender");

extern const hci_transport_t h4_controller;
/* JieLi declares the selected transport in its public header. SI keeps
 * this pointer private to the controller. */
#ifndef HCI_TRANSPORT_DECLARED
extern const hci_transport_t *hci_transport;
#endif

#endif
