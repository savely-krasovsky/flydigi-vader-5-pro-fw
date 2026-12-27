#ifndef SI_LE_TIMING_H
#define SI_LE_TIMING_H

#include "bluetooth/le_radio.h"

void le_set_channels(LeRadio *radio, const uint8_t channels[5]);
void le_set_adv_channels(LeSlot *slot, uint8_t channels);
void le_set_filter(LeRadio *radio, unsigned policy);
void le_set_instant(LeSlot *slot, unsigned event);
void le_set_mode(LeSlot *slot, unsigned mode, unsigned latency, unsigned count);

/* Advertising uses a fixed width. Connections update it as their clocks drift. */
inline void le_set_window(LeRadio *radio, unsigned lead, uint32_t duration)
{
    radio->frame.window[0] = duration;
    radio->frame.window[1] = duration >> 16;
    radio->frame.extended_window = lead;
    radio->window = duration;
}

void le_set_widening(LeRadio *radio, int duration);
void le_set_interval(LeSlot *slot, unsigned interval);
void le_clear_timeout(LeSlot *slot);
void le_adv_timeout(LeSlot *slot);
void le_update_compensation(LeSlot *slot);
void le_prepare_rx(LeRadio *radio, const struct LeReceive *packet, unsigned bank);

bool le_advance_window(LeSlot *slot, unsigned advance, unsigned width);

#endif
