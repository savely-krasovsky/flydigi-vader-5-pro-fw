#include "apps/gamepad/switch/rumble.h"
#include "apps/gamepad/switch/rumble_band.h"
#include "apps/gamepad/switch/rumble_usb.h"
#include "apps/gamepad/switch/session.h"

enum { LEVEL_BIAS = 64, LEVEL_SILENT = 96, MOTOR_FULL = 255 };

/* These silent presets compare the original wire bytes, including the
 * frequency extension in the low bit of the amplitude. */
static inline uint8_t wireless_high(uint8_t frequency, uint8_t amplitude)
{
    uint8_t active = 1;
    if (frequency == 128) {
        active = amplitude != 140;
        if (amplitude != 56)
            return active;
        active = 0;
    } else {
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

uint8_t switch_rumble_wireless(uint8_t *history, RumbleBand *band)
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
        frequency += FREQUENCY_EXTENSION;
        --amplitude;
    }
    if (amplitude > 2 && !(frequency & 3)) {
        if (amplitude <= HIGH_AMPLITUDE_MAX)
            active = wireless_high(raw_frequency, raw_amplitude);
    } else {
        if (special_band(band, history, raw_frequency, raw_amplitude, false))
            return 1;
    }

    /* A new report can replace the low band between the two byte reads.
     * Preset selection uses the frequency sampled before publication. */
    uint8_t low_frequency = incoming->low_frequency;
    uint16_t low = low_frequency;
    uint8_t level = incoming->low_amplitude;
    *history = level;
    /* Bit 7 is not part of the frequency. Zero is valid here. USB requires a
     * nonzero decoded frequency. */
    if ((int8_t)low < 0)
        low -= LOW_FREQUENCY_TOP;
    uint8_t final_level = 0;
    if (low <= LOW_FREQUENCY_MAX) {
        if (level >= LEVEL_FIRST && level <= LEVEL_LAST) {
            /* A preset still updates history when the high band is active. */
            if (low_preset(low_frequency, level, history, false) || active)
                return 1;
            /* Wireless publishes the unbiased amplitude before doubling it. */
            if (level != LEVEL_SILENT) {
                level -= LEVEL_BIAS;
                *history = level;
                active = 1;
                final_level = level << 1;
            }
        }
    }
    *history = final_level;
    return active;
}

void switch_rumble_apply(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level)
{
    if (rumble_overridden())
        return;
    RumblePacket *packet = &session->rumble;
    session->motor_level = 0;
    /* Decode both motors on the same transport. Store the left result
     * before decoding the right band. */
    uint8_t left, right;
    if (session->usb) {
        left = switch_rumble_usb(usb_level, &packet->motor[MOTOR_LEFT]);
        session->motor_level = left;
        right = switch_rumble_usb(usb_level, &packet->motor[MOTOR_RIGHT]);
    } else {
        left = switch_rumble_wireless(wireless_level, &packet->motor[MOTOR_LEFT]);
        session->motor_level = left;
        right = switch_rumble_wireless(wireless_level, &packet->motor[MOTOR_RIGHT]);
    }
    if (left) {
        rumble_extend(MOTOR_LEFT);
        session->motor_level = left = MOTOR_FULL;
    }
    if (right) {
        rumble_extend(MOTOR_RIGHT);
        right = MOTOR_FULL;
    }
    rumble_update(left, right);
}

void switch_rumble_receive(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                           const uint8_t *data)
{
    uint8_t *out = (uint8_t *)&session->rumble;
    if (session->usb) {
        for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
            out[i] = data[i];
    } else {
        for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
            out[i] = data[i + SWITCH_ACL_PREFIX];
    }
    switch_rumble_apply(session, wireless_level, usb_level);
}
