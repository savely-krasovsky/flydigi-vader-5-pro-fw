#ifndef SI_RADIO_TX_H
#define SI_RADIO_TX_H

#include "bluetooth/baseband.h"

void radio_fill_tx(RadioLink *link);
bool radio_tx_empty(RadioLink *link);

#endif
