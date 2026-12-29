#ifndef SI_SWITCH_RUMBLE_BAND_H
#define SI_SWITCH_RUMBLE_BAND_H

#include "apps/gamepad/switch/rumble.h"

/* The high frequency has a ninth bit in the low bit of its amplitude. */
enum { FREQUENCY_EXTENSION = 256, HIGH_AMPLITUDE_MAX = 200 };
/* The low band: bit 7 of the frequency belongs to the amplitude, and only
 * these amplitudes run a motor. */
enum { LOW_FREQUENCY_TOP = 0x80, LOW_FREQUENCY_MAX = 127, LEVEL_FIRST = 65, LEVEL_LAST = 114 };

static inline uint8_t expand_level(uint8_t value)
{
    return (value << 1) ^ 0x80;
}

/* Outside the usual high-band range, one pair modifies the packet
 * and another expands the previous low level. */
static inline bool special_band(RumbleBand *band, uint8_t *history, uint8_t frequency,
                                uint8_t amplitude, bool usb)
{
    if (!usb) {
        if (frequency == 3) {
            if (amplitude != 24)
                return false;
            *history = expand_level(*history);
            return true;
        }
        if (frequency == 26)
            return amplitude == 24;
    }
    if (frequency == 194) {
        if (amplitude == 3)
            return true;
        if (amplitude == 0 && band->low_frequency == 15) {
            band->high_amplitude = 170;
            return true;
        }
    }
    if (!usb)
        return false;
    if (frequency == 26 && amplitude == 24)
        return true;
    if (frequency == 3 && amplitude == 24) {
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
        case 51:
            return apply_level(history, level, 114, 100);
        case 64:
            return apply_level(history, level, 114, 100) || apply_level(history, level, 82, 36);
        case 90:
            return usb && apply_level(history, level, 87, 46);
        default:
            return false;
    }
}

#endif
