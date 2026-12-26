#ifndef SI_LE_RX_H
#define SI_LE_RX_H

#include "bluetooth/le_radio.h"

enum { LE_RX_CAPACITY = 255 };

struct LeReceive *le_rx_alloc(unsigned size);
bool le_rx_refill(LeRadio *radio, unsigned bank);

#endif
