#ifndef SI_RADIO_RX_H
#define SI_RADIO_RX_H

#include "sdk/btctrler/baseband.h"
#include "sdk/btctrler/rx_banks.h"

void radio_process_rx(RadioLink *link, RadioFrame *frame, unsigned first,
                      const RadioRxSnapshot *pending, unsigned slot);

#endif
