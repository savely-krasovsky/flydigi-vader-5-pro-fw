#ifndef SI_LE_PERIPHERAL_H
#define SI_LE_PERIPHERAL_H

#include "bluetooth/le_link.h"

extern const uint16_t sleep_accuracy_ppm[8];
void le_adv_received(void *context, struct LeReceive *packet);
void le_peripheral_connected(LeLink *link, struct LeReceive *packet);

static inline uint16_t le_window_widening(const LeParameters *parameters)
{
    unsigned ppm = sleep_accuracy_ppm[parameters->hop_and_accuracy >> 5];
    unsigned uncertainty = (500 + ppm) * parameters->interval * (1u + parameters->latency);
    return 2 * (uncertainty / 800 + 1);
}

#endif
