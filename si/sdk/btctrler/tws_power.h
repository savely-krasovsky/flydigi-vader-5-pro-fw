#ifndef SI_TWS_POWER_H
#define SI_TWS_POWER_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

int tws_power_build(LmpConnection *link, void *output, int option);
int tws_power_exchange(LmpConnection *link, void *data, int length, void *reply);
void tws_power_receive(LmpConnection *link, void *data, int length);

#endif
