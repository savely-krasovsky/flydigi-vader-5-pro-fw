#ifndef SI_LE_RX_H
#define SI_LE_RX_H

#include "bluetooth/le_radio.h"
#include "system/interrupt.h"

enum { LE_RX_CAPACITY = 255 };

struct LeLink;
typedef void (*LeDelivery)(struct LeLink *link, struct LeReceive *packet);

extern const LeDelivery le_central_control;
void le_rx_deliver(LeRadio *radio, LeDelivery deliver);
struct LeReceive *le_rx_alloc(unsigned size);
uint8_t le_rx_refill(LeRadio *radio, int bank);
void le_rx_frame(LeSlot *slot, struct LeReceive *packet, uint8_t bank);
INTERRUPT void le_rx_irq(void);

#endif
