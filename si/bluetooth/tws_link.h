#ifndef SI_TWS_LINK_H
#define SI_TWS_LINK_H

#include "bluetooth/lmp.h"
#include <stdint.h>

extern uint8_t tws_esco_countdown;
int tws_link_build(LmpConnection *connection, uint8_t *output, int option);
int tws_link_exchange(LmpConnection *connection, uint8_t *data, int length, uint8_t *reply);
int tws_slot_build(LmpConnection *connection, uint8_t *output, int option);
int tws_slot_exchange(LmpConnection *connection, uint8_t *data, int length, uint8_t *reply);
void tws_slot_receive(LmpConnection *connection, uint8_t *data, int length);

#endif
