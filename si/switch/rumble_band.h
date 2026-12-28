#ifndef SI_SWITCH_RUMBLE_BAND_H
#define SI_SWITCH_RUMBLE_BAND_H

#include "switch/rumble.h"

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
        if (__builtin_expect(frequency == 3, false)) {
            if (__builtin_expect(amplitude != 24, true))
                return false;
            *history = expand_level(*history);
            return true;
        }
        __asm__ volatile("" : : "r"(amplitude));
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
