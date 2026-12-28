#ifndef SI_TWS_LMP_H
#define SI_TWS_LMP_H

#include "bluetooth/lmp.h"
#include <stdint.h>

int tws_lmp_build(LmpConnection *link, uint8_t *output, int option);
void tws_lmp_sent(LmpConnection *link);
int tws_lmp_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
int tws_afh_build(LmpConnection *link, uint8_t *output, int option);
void tws_afh_sent(LmpConnection *link);
int tws_afh_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_afh_receive(LmpConnection *link, uint8_t *data, int length);

#endif
