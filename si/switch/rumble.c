#include "switch/rumble_band.h"

/* Both motors on this transport share the low-band history. */
static uint8_t wireless_level;

/* These silent presets compare the original wire bytes, including
 * the frequency extension in the low bit of the amplitude. */
static inline bool wireless_high(uint8_t frequency, uint8_t amplitude)
{
    if (frequency == 128 || frequency == 124) {
        if (amplitude == 56)
            return false;
        return frequency == 128 ? amplitude != 140 : amplitude != 24;
    }
    return frequency != 120 || amplitude != 24;
}

uint8_t switch_rumble_wireless(RumbleBand *band)
{
    /* The receiver samples both high bytes before deciding whether
     * to use the low band, even for unsupported frequencies. */
    const volatile RumbleBand *incoming = band;
    uint8_t raw_frequency = incoming->high_frequency;
    uint8_t raw_amplitude = incoming->high_amplitude;
    uint16_t frequency = raw_frequency;
    uint8_t amplitude = raw_amplitude;
    uint8_t active = 0;
    if (amplitude & 1) {
        frequency += 256;
        --amplitude;
    }
    if (amplitude > 2 && !(frequency & 3)) {
        if (amplitude <= 200)
            active = wireless_high(raw_frequency, raw_amplitude);
    } else if (special_band(band, &wireless_level, raw_frequency, raw_amplitude))
        return 1;

    /* A new report can replace the low band between the two byte reads.
     * Preset selection uses the frequency sampled before publication. */
    uint8_t low_frequency = incoming->low_frequency;
    uint16_t low = low_frequency;
    uint8_t level = incoming->low_amplitude;
    wireless_level = level;
    /* SI strips bit 7 before the frequency range check. Zero is valid
     * here. USB requires a nonzero decoded frequency. */
    if ((int8_t)low < 0)
        low -= 128;
    if (low > 127) {
        wireless_level = 0;
        return active;
    }
    if (level < 65 || level > 114) {
        wireless_level = 0;
        return active;
    }
    /* A preset still updates history when the high band is active. */
    if (low_preset(low_frequency, level, &wireless_level, false))
        return 1;
    if (active)
        return 1;

    /* Wireless publishes the unbiased amplitude before doubling it. */
    if (level == 96) {
        level = 0;
    } else {
        level -= 64;
        wireless_level = level;
        active = 1;
    }
    wireless_level = level << 1;
    return active;
}
