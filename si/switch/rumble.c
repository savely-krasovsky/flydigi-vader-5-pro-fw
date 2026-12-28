#include "switch/rumble_band.h"

/* Both motors on this transport share the low-band history. */
static uint8_t wireless_level;

/* Empty constraints keep the sampled bytes live without emitting instructions.
 * These silent presets compare the original wire bytes, including
 * the frequency extension in the low bit of the amplitude. Keep
 * the 128 decision distinct from the 124 and 120 checks. */
static inline uint8_t wireless_high(uint8_t frequency, uint8_t amplitude)
{
    uint8_t active = 1;
    if (frequency == 128) {
        active = amplitude != 140;
        __asm__ volatile("" : : "r"(active));
        if (amplitude != 56)
            return active;
        active = 0;
    } else {
        __asm__ volatile("" : : "r"(amplitude));
        if (frequency == 124) {
            if (amplitude != 24 && amplitude != 56)
                return active;
            active = 0;
        }
    }
    if (frequency == 120 && amplitude == 24)
        active = 0;
    return active;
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
    } else {
        /* The wireless path tests the history expansion before the
         * rewrite. Initialize the inactive result before either test. */
        __asm__ volatile("" : : "r"(active));
        if (special_band(band, &wireless_level, raw_frequency, raw_amplitude, false))
            return 1;
    }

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
    uint8_t final_level = 0;
    if (low <= 127) {
        /* SI checks the frequency before the sampled level. */
        __asm__ volatile("" : : "r"(level));
        if (level >= 65 && level <= 114) {
            /* A preset still updates history when the high band is active. */
            if (low_preset(low_frequency, level, &wireless_level, false) || active)
                return 1;
            /* Wireless publishes the unbiased amplitude before doubling it. */
            if (level != 96) {
                level -= 64;
                wireless_level = level;
                active = 1;
                final_level = level << 1;
            }
        }
    }
    wireless_level = final_level;
    return active;
}
