#ifndef SI_SLOT_MASK_H
#define SI_SLOT_MASK_H

#include <stdbool.h>

void mask_even_slots(void);
void mask_odd_slots(void);
void unmask_slots(void);
void radio_schedule_bit(unsigned bit, bool set);

#endif
