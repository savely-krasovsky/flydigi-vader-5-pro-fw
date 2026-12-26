#ifndef SI_LE_PERIPHERAL_H
#define SI_LE_PERIPHERAL_H

#include "bluetooth/le_link.h"

extern const uint16_t sleep_accuracy_ppm[8];
void le_adv_received(void *context, struct LeReceive *packet);
void le_peripheral_connected(LeLink *link, struct LeReceive *packet);
uint16_t le_window_widening(const LeParameters *parameters);

#endif
