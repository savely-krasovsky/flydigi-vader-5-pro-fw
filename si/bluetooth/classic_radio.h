#ifndef SI_CLASSIC_RADIO_H
#define SI_CLASSIC_RADIO_H

#include "system/interrupt.h"

INTERRUPT void classic_rx_irq(void);
void classic_radio_start(void);
void classic_state_reset(void);

#endif
