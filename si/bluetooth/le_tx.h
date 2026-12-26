#ifndef SI_LE_TX_H
#define SI_LE_TX_H

#include "bluetooth/le_radio.h"

LePacket *le_tx_alloc(unsigned size);
void le_tx_refresh(LeSlot *slot, unsigned index, bool available);
void le_tx_service(LeSlot *slot);
void le_tx_wake(LeSlot *slot);
void le_send_control(LeSlot *slot, void (*sent)(void *), unsigned llid, const uint8_t *payload,
                     unsigned length);
void le_send_data(LeSlot *slot, unsigned llid, const uint8_t *payload, unsigned length);

#endif
