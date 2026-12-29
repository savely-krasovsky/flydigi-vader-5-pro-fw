#include "apps/gamepad/switch/rumble_usb.h"
#include "apps/gamepad/switch/rumble_band.h"

static inline bool usb_high(const RumbleBand *band, uint16_t frequency, uint8_t amplitude)
{
    if (amplitude > HIGH_AMPLITUDE_MAX || !frequency || frequency > 287)
        return false;
    if (amplitude <= 32) {
        if (frequency != 240)
            return false;
    } else {
        switch (frequency) {
            case 12:
            case 24:
            case 100:
            case 104:
            case 108:
            case 112:
            case 116:
            case 124:
            case 132:
            case 136:
            case 140:
            case 144:
            case 148:
            case 152:
            case 156:
            case 160:
            case 164:
            case 224:
            case 236:
            case 248:
            case 256:
            case 268:
            case 276:
            case 280:
                return false;
            case 120:
                if (amplitude != 88)
                    return false;
                break;
            default:
                break;
        }
    }
    return !(band->high_frequency == 128 && band->high_amplitude == 140);
}

static inline bool usb_low(uint8_t *history, const RumbleBand *band)
{
    /* The history may be a byte of the band for all the compiler knows, so
     * the frequency is read before the store, once, as the factory code does. */
    uint8_t frequency = band->low_frequency;
    uint16_t low = frequency;
    uint8_t level = band->low_amplitude;
    *history = level;
    if (low & LOW_FREQUENCY_TOP)
        low -= LOW_FREQUENCY_TOP;
    if (!low || low > LOW_FREQUENCY_MAX || level < LEVEL_FIRST || level > LEVEL_LAST)
        return false;
    if (low_preset(frequency, level, history, true))
        return true;
    if (level >= 79 && level <= 109) {
        bool active = false;
        if ((level == 91 && (low == 27 || low == 23)) ||
            (level == 87 && (low == 75 || low == 71))) {
            level = expand_level(level);
            *history = level;
            active = true;
        }
        if (low == 23 && level == 90) {
            *history = expand_level(*history);
            return true;
        }
        return active;
    }
    if (low == 54 && level == 67)
        return false;
    switch (low) {
        case 1:
        case 49:
        case 50:
        case 51:
        case 52:
        case 53:
        case 54:
        case 55:
            if (level > 74)
                return false;
            break;
        case 60:
        case 62:
        case 66:
        case 67:
        case 93:
        case 94:
        case 95:
        case 96:
        case 97:
        case 98:
        case 99:
        case 100:
        case 101:
        case 102:
        case 103:
            return false;
        default:
            break;
    }
    *history = expand_level(level);
    return true;
}

bool switch_rumble_usb(uint8_t *history, RumbleBand *band)
{
    uint8_t raw_frequency = band->high_frequency;
    uint8_t raw_amplitude = band->high_amplitude;
    uint16_t frequency = raw_frequency;
    uint8_t amplitude = raw_amplitude;
    /* The high frequency extends into bit zero of the next byte. */
    if (amplitude & 1) {
        frequency += FREQUENCY_EXTENSION;
        --amplitude;
    }
    if (!(frequency & 3) && amplitude >= 2) {
        if (usb_high(band, frequency, amplitude))
            return true;
    } else if (special_band(band, history, raw_frequency, raw_amplitude, true))
        return true;
    return usb_low(history, band);
}
