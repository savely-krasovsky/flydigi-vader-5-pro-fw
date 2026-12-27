#ifndef SI_LE_TX_H
#define SI_LE_TX_H

#include "bluetooth/le_radio.h"

LePacket *le_tx_alloc(unsigned size);
void le_tx_refresh(LeSlot *slot, uint8_t index, uint8_t available);
void le_tx_service(LeSlot *slot);
void le_tx_wake(LeSlot *slot);
void le_send_control(LeSlot *slot, void (*sent)(void *), uint8_t llid, const uint8_t *payload,
                     int length);
void le_send_data(LeSlot *slot, uint8_t llid, const uint8_t *payload, int length);

#endif
