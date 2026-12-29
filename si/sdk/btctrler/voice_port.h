#ifndef SI_VOICE_PORT_H
#define SI_VOICE_PORT_H

#include "sdk/btctrler/baseband.h"
#include "driver/br23.h"
#include <stdbool.h>
#include <stdint.h>

/* What the schedule words tell the voice channel. */
enum { VOICE_SLOTS_WINDOW = 0, VOICE_SLOTS_IDLE = 3 };

void radio_voice_buffers(void);
void radio_voice_disable(unsigned channel);
void radio_voice_slots(unsigned mask);
void radio_voice_close(RadioLink *link);

void voice_set_interval(VoicePort *port, bool enhanced, bool sco, uint8_t address);
void voice_set_format(VoicePort *port, uint8_t transmit, uint16_t tx_length, uint8_t receive,
                      uint16_t rx_length);

#endif
