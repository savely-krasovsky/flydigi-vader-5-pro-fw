#ifndef SI_LE_SCHEDULER_H
#define SI_LE_SCHEDULER_H

#include "kernel/interrupt.h"

unsigned le_next_slot(void);
void le_radio_start(void);
void le_radio_stop(void);

#endif
