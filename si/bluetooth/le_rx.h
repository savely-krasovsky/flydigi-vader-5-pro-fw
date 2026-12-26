#ifndef SI_LE_RX_H
#define SI_LE_RX_H

#include "bluetooth/le_radio.h"
#include "system/interrupt.h"

enum { LE_RX_CAPACITY = 255 };

struct LeLink;
typedef void (*LeDelivery)(struct LeLink *link, struct LeReceive *packet);

void le_rx_deliver(LeRadio *radio, LeDelivery deliver);
struct LeReceive *le_rx_alloc(unsigned size);
bool le_rx_refill(LeRadio *radio, unsigned bank);
void le_rx_frame(LeSlot *slot, struct LeReceive *packet, unsigned bank);
INTERRUPT void le_rx_irq(void);

#endif
