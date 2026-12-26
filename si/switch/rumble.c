#include "switch/rumble.h"
#include "reconstruction/ram.h"
#include <string.h>

/* Each transport keeps one low-band history byte, shared by both motors.
 * SI turns a matching frequency/amplitude pair into a full-strength request. */
static uint8_t wireless_level, usb_level;

static uint8_t expand(uint8_t value)
{
    return (value << 1) ^ 0x80;
}

static bool special(RumbleBand *band, uint8_t *level)
{
    switch (band->high_frequency) {
        case 3:
            if (band->high_amplitude != 24)
                return false;
            *level = expand(*level);
            return true;
        case 26:
            return band->high_amplitude == 24;
        case 194:
            if (band->high_amplitude == 3)
                return true;
            if (!band->high_amplitude && band->low_frequency == 15) {
                band->high_amplitude = 170;
                return true;
            }
            return false;
        default:
            return false;
    }
}

static bool usb_high(const RumbleBand *band)
{
    /* Bit zero of the second byte extends the high frequency to nine bits. */
    unsigned frequency = band->high_frequency | ((band->high_amplitude & 1) << 8);
    unsigned amplitude = band->high_amplitude & 0xfe;
    if (!frequency || frequency > 287 || amplitude > 200)
        return false;
    if (amplitude <= 32)
        return frequency == 240;
    if (frequency >= 136 && frequency <= 164)
        return false;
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
        case 224:
        case 236:
        case 248:
        case 256:
        case 268:
        case 276:
        case 280:
            return false;
        case 120:
            return amplitude == 88;
        case 128:
            return band->high_amplitude != 140;
        default:
            return true;
    }
}

static bool low_preset(const RumbleBand *band, uint8_t *level)
{
    uint8_t frequency = band->low_frequency;
    if (frequency == 64 && band->low_amplitude == 82) {
        *level = 36;
        return true;
    }
    if ((frequency == 64 || frequency == 51 || frequency == 3) && band->low_amplitude == 114) {
        *level = 100;
        return true;
    }
    return false;
}

static bool usb_low(unsigned frequency, unsigned amplitude)
{
    if (amplitude >= 79 && amplitude <= 109) {
        switch (amplitude) {
            case 87:
                return frequency == 71 || frequency == 75;
            case 90:
                return frequency == 23;
            case 91:
                return frequency == 23 || frequency == 27;
            default:
                return false;
        }
    }
    if (frequency == 54 && amplitude == 67)
        return false;
    if (frequency == 1 || (frequency >= 49 && frequency <= 55))
        return amplitude <= 74;
    if (frequency == 60 || frequency == 62 || frequency == 66 || frequency == 67)
        return false;
    return frequency < 93 || frequency > 103;
}

bool switch_rumble_usb(RumbleBand *band)
{
    if ((band->high_frequency & 3) || band->high_amplitude < 2) {
        if (special(band, &usb_level))
            return true;
    } else if (usb_high(band))
        return true;

    unsigned frequency = band->low_frequency & 0x7f;
    uint8_t amplitude = band->low_amplitude;
    usb_level = amplitude;
    if (!frequency || amplitude < 65 || amplitude > 114)
        return false;
    if (band->low_frequency == 90 && amplitude == 87) {
        usb_level = 46;
        return true;
    }
    if (low_preset(band, &usb_level))
        return true;
    if (!usb_low(frequency, amplitude))
        return false;
    usb_level = expand(amplitude);
    return true;
}

bool switch_rumble_wireless(RumbleBand *band)
{
    uint8_t frequency = band->high_frequency;
    uint8_t amplitude = band->high_amplitude;
    bool active = false;
    if ((frequency & 3) || amplitude < 4) {
        if (special(band, &wireless_level))
            return true;
    } else if ((amplitude & 0xfe) <= 200) {
        if (frequency == 128)
            active = amplitude != 140 && amplitude != 56;
        else if (frequency == 124)
            active = amplitude != 24 && amplitude != 56;
        else
            active = frequency != 120 || amplitude != 24;
    }

    amplitude = band->low_amplitude;
    wireless_level = amplitude;
    if (amplitude < 65 || amplitude > 114) {
        wireless_level = 0;
        return active;
    }
    if (low_preset(band, &wireless_level) || active)
        return true;
    if (amplitude == 96) {
        wireless_level = 0;
        return false;
    }
    wireless_level = expand(amplitude);
    return true;
}

static void extend(Motor motor)
{
    Rumble *rumble = &controller.rumble;
    if (!rumble->timeout[motor])
        rumble->timeout[motor] = 20;
    else if (rumble->timeout[motor] <= 4 && !rumble->kick[motor])
        rumble->timeout[motor] += 5;
    rumble->request[motor] = 255;
}

void switch_rumble_apply(void)
{
    if (controller.rumble_override)
        return;
    RumblePacket *packet = &controller.switch_rumble;
    controller.rumble_level = 0;
    bool (*decode)(RumbleBand *) =
        controller.switch_usb ? switch_rumble_usb : switch_rumble_wireless;
    bool left = decode(&packet->motor[MOTOR_LEFT]);
    controller.rumble_level = left;
    bool right = decode(&packet->motor[MOTOR_RIGHT]);
    if (left) {
        extend(MOTOR_LEFT);
        controller.rumble_level = 255;
    }
    if (right)
        extend(MOTOR_RIGHT);
    rumble_update(left ? 255 : 0, right ? 255 : 0);
}

void switch_rumble_receive(const uint8_t *data)
{
    if (!controller.switch_usb)
        data += 9;
    memcpy(&controller.switch_rumble, data, sizeof controller.switch_rumble);
    switch_rumble_apply();
}
