#ifndef SI_TWS_LINK_H
#define SI_TWS_LINK_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

extern uint8_t tws_esco_countdown;
int tws_link_build(LmpConnection *connection, void *output, int option);
int tws_link_exchange(LmpConnection *connection, void *data, int length, void *reply);
int tws_slot_build(LmpConnection *connection, void *output, int option);
int tws_slot_exchange(LmpConnection *connection, void *data, int length, void *reply);
void tws_slot_receive(LmpConnection *connection, void *data, int length);

#endif
