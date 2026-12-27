#ifndef SI_SWITCH_RUMBLE_BAND_H
#define SI_SWITCH_RUMBLE_BAND_H

#include "switch/rumble.h"

static inline uint8_t expand_level(uint8_t value)
{
    return (value << 1) ^ 0x80;
}

/* Outside the usual high-band range, one pair modifies the packet
 * and another expands the previous low level. */
static inline bool special_band(RumbleBand *band, uint8_t *history)
{
    if (band->high_frequency == 194) {
        if (band->high_amplitude == 3)
            return true;
        if (band->high_amplitude == 0 && band->low_frequency == 15) {
            band->high_amplitude = 170;
            return true;
        }
    }
    if (band->high_frequency == 26 && band->high_amplitude == 24)
        return true;
    if (band->high_frequency == 3 && band->high_amplitude == 24) {
        *history = expand_level(*history);
        return true;
    }
    return false;
}

static inline bool apply_level(uint8_t *history, uint8_t level, uint8_t trigger, uint8_t value)
{
    if (level != trigger)
        return false;
    *history = value;
    return true;
}

/* Match presets on the complete frequency byte before discarding bit 7. */
static inline bool low_preset(uint8_t frequency, uint8_t level, uint8_t *history, bool usb)
{
    switch (frequency) {
        case 3:
            return apply_level(history, level, 114, 100);
        case 51:
            return apply_level(history, level, 114, 100);
        case 64:
            return apply_level(history, level, 114, 100) || apply_level(history, level, 82, 36);
        case 90:
            return usb && apply_level(history, level, 87, 46);
    }
    return false;
}

#endif
