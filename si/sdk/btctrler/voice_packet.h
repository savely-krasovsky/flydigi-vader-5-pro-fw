#ifndef SI_VOICE_PACKET_H
#define SI_VOICE_PACKET_H

#include "sdk/btctrler/baseband.h"

unsigned radio_voice_space(unsigned index, unsigned size);
unsigned radio_voice_delay(RadioLink *link);
void radio_voice_tick(void *context);

#endif
