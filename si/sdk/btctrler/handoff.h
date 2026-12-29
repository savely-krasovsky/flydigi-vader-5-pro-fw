#ifndef SI_HANDOFF_H
#define SI_HANDOFF_H

#include "sdk/btctrler/baseband.h"

void discovery_cancel_alarm(void);

void radio_prepare_rx(RadioLink *link, unsigned bank);

void radio_stop_inquiry(void);

void radio_stop_random_page(void);

#endif
