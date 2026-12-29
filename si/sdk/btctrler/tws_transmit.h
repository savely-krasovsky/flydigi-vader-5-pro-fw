#ifndef SI_TWS_TRANSMIT_H
#define SI_TWS_TRANSMIT_H

#include "sdk/btctrler/bulk.h"

TransmitPacket *tws_tx_alloc(unsigned size);
unsigned tws_tx_space(void);
void tws_request(unsigned task);

void tws_send_pending(TransmitPacket *out);

#endif
