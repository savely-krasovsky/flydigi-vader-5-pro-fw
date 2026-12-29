#ifndef SI_TWS_LMP_H
#define SI_TWS_LMP_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

int tws_lmp_build(LmpConnection *link, void *output, int option);
void tws_lmp_sent(LmpConnection *link);
int tws_lmp_exchange(LmpConnection *link, void *data, int length, void *reply);
int tws_afh_build(LmpConnection *link, void *output, int option);
void tws_afh_sent(LmpConnection *link);
int tws_afh_exchange(LmpConnection *link, void *data, int length, void *reply);
void tws_afh_receive(LmpConnection *link, void *data, int length);

#endif
