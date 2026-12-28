#ifndef SI_TWS_POWER_H
#define SI_TWS_POWER_H

#include "bluetooth/lmp.h"
#include <stdint.h>

int tws_power_build(LmpConnection *link, uint8_t *output, int option);
int tws_power_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_power_receive(LmpConnection *link, uint8_t *data, int length);

#endif
