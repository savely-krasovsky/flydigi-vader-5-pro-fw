#ifndef SI_LE_SLOT_H
#define SI_LE_SLOT_H

#include "bluetooth/le_radio.h"

extern uint8_t le_active_slots;
LeSlot *le_slot_open(void);
void le_slot_close(LeSlot *slot);
void le_cancel_power(LeSlot *slot);
void le_rearm_sleep(void);

#endif
