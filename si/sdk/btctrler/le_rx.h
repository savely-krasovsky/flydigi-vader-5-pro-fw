#ifndef SI_LE_RX_H
#define SI_LE_RX_H

#include "sdk/btctrler/le_radio.h"
#include "kernel/interrupt.h"

struct LeLink;
typedef void (*LeDelivery)(struct LeLink *link, struct LeReceive *packet);

void le_peer_address(LeRadio *radio, unsigned kind, const uint8_t address[6]);
void le_rx_deliver(LeRadio *radio, LeDelivery deliver);
struct LeReceive *le_rx_alloc(unsigned size);
uint8_t le_rx_refill(LeRadio *radio, int bank);
void le_rx_frame(LeSlot *slot, struct LeReceive *packet, uint8_t bank);
INTERRUPT void le_rx_irq(void);

#endif
