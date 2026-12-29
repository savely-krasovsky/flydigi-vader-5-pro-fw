#ifndef SI_LE_PERIPHERAL_H
#define SI_LE_PERIPHERAL_H

#include "sdk/btctrler/le_link.h"

extern const uint16_t sleep_accuracy_ppm[8];
void le_adv_received(void *context, struct LeReceive *packet);

/* The sleep clock of this side. */
enum { LE_LOCAL_ACCURACY_PPM = 500 };

/* At 1 ppm the clocks drift by 1 us in this many units of 1.25 ms. */
enum { LE_INTERVALS_PER_US = 800 };

static inline uint16_t le_window_widening(const LeParameters *parameters)
{
    unsigned ppm = sleep_accuracy_ppm[parameters->hop_and_accuracy >> LE_ACCURACY_SHIFT];
    unsigned uncertainty =
        (LE_LOCAL_ACCURACY_PPM + ppm) * parameters->interval * (1u + parameters->latency);
    return 2 * (uncertainty / LE_INTERVALS_PER_US + 1);
}

#endif
