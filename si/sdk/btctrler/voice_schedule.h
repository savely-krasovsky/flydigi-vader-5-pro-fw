#ifndef SI_VOICE_SCHEDULE_H
#define SI_VOICE_SCHEDULE_H

#include "sdk/btctrler/baseband.h"
#include <stdbool.h>

void radio_voice_schedule(unsigned mask, bool transmit, bool receive);
int radio_voice_yield(RadioLink *link);
void radio_voice_retry(void *context);

#endif
