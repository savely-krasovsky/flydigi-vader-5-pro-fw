#ifndef SI_LE_SLOT_H
#define SI_LE_SLOT_H

#include "bluetooth/le_radio.h"

void le_arbitrate(void);
LeSlot *le_slot_open(void);
void le_slot_close(LeSlot *slot);
void le_cancel_power(LeSlot *slot);

void le_radio_free(LeRadio *radio);

#endif
