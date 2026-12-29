#ifndef SI_LE_SLOT_H
#define SI_LE_SLOT_H

#include "sdk/btctrler/le_radio.h"

LeSlot *le_slot_alloc(void);
LeRadio *le_radio_alloc(void);
void le_attach(uint8_t index, LeRadio *radio);
void le_standby(LeSlot *slot);
LeSlot *le_slot_open(void);
void le_slot_close(LeSlot *slot);
void le_cancel_power(LeSlot *slot);
void le_radio_free(LeRadio *radio);

#endif
