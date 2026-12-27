#include "switch/rumble_band.h"

/* Both motors on this transport share the low-band history. */
static uint8_t wireless_level;

bool switch_rumble_wireless(RumbleBand *band)
{
    /* The receiver samples both high bytes before deciding whether
     * to use the low band, even for unsupported frequencies. */
    const volatile RumbleBand *incoming = band;
    uint8_t frequency = incoming->high_frequency;
    uint8_t amplitude = incoming->high_amplitude;
    bool active = false;
    if ((frequency & 3) || amplitude < 4) {
        if (special_band(band, &wireless_level, frequency, amplitude))
            return true;
    } else if ((amplitude & 0xfe) <= 200) {
        if (frequency == 128)
            active = amplitude != 140 && amplitude != 56;
        else if (frequency == 124)
            active = amplitude != 24 && amplitude != 56;
        else
            active = frequency != 120 || amplitude != 24;
    }

    /* A new report can replace the low band between the two byte reads.
     * Preset selection uses the frequency sampled before publication. */
    frequency = incoming->low_frequency;
    amplitude = incoming->low_amplitude;
    wireless_level = amplitude;
    if (amplitude < 65 || amplitude > 114) {
        wireless_level = 0;
        return active;
    }
    if (low_preset(frequency, amplitude, &wireless_level, false) || active)
        return true;
    /* Wireless publishes the unbiased amplitude before doubling it. */
    if (amplitude == 96) {
        amplitude = 0;
    } else {
        amplitude -= 64;
        wireless_level = amplitude;
        active = true;
    }
    wireless_level = amplitude << 1;
    return active;
}
