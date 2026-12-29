#ifndef SI_AFH_H
#define SI_AFH_H

#include "sdk/btctrler/baseband.h"

void afh_fill_channels(uint8_t *channels, const uint8_t *map);
void afh_apply(RadioFrame *frame, const uint8_t *map);
void afh_timeout(void *context);
unsigned afh_sniff_delay(RadioLink *link, uint32_t instant);
void afh_schedule(RadioLink *link, uint32_t instant, uint8_t enabled, const uint8_t *map);

#endif
