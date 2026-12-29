#ifndef SI_AUDIO_QUEUE_H
#define SI_AUDIO_QUEUE_H

#include "sdk/btctrler/baseband.h"
#include "sdk/btctrler/lmp.h"
#include <stdbool.h>

void lmp_discard_audio(LmpConnection *connection);
unsigned lmp_audio_queued(LmpConnection *connection);
unsigned lmp_audio_space(LmpConnection *connection);
bool radio_rx_ready(RadioLink *link);

void radio_voice_trim(void);

#endif
