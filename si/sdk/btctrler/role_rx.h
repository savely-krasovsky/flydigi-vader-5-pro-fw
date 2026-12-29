#ifndef SI_ROLE_RX_H
#define SI_ROLE_RX_H

#include "sdk/btctrler/baseband.h"

void radio_role_timeout(void);
void radio_role_received(RadioFrame *frame, RadioLink *link);

#endif
