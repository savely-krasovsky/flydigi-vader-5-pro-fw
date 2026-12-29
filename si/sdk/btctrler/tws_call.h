#ifndef SI_TWS_CALL_H
#define SI_TWS_CALL_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

int tws_call_build(LmpConnection *link, void *output, int option);
void tws_call_sent(LmpConnection *link);
void tws_call_receive(LmpConnection *link, void *data, int length);
int tws_call_exchange(LmpConnection *link, void *data, int length, void *reply);
void tws_call_event(LmpConnection *link, int event, void *context);

#endif
