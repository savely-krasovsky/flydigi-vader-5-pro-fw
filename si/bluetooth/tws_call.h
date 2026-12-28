#ifndef SI_TWS_CALL_H
#define SI_TWS_CALL_H

#include "bluetooth/lmp.h"
#include <stdint.h>

int tws_call_build(LmpConnection *link, uint8_t *output, int option);
void tws_call_sent(LmpConnection *link);
void tws_call_receive(LmpConnection *link, uint8_t *data, int length);
int tws_call_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_call_event(LmpConnection *link, int event, void *context);

#endif
