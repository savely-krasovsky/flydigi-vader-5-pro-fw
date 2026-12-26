#ifndef SI_LE_ADV_H
#define SI_LE_ADV_H

#include "bluetooth/le_radio.h"

uint8_t le_adv_parameters(const uint8_t *parameters);
void le_adv_data(const uint8_t *parameters);
void le_scan_response(const uint8_t *parameters);
uint8_t le_adv_enable(void);
uint8_t le_adv_disable(void);
void le_adv_received(void *context, struct LeReceive *packet);

#endif
