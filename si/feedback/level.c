#include "feedback/rumble.h"
#include "feedback/rumble_state.h"

static inline uint8_t disable_channel(uint8_t *kick, MotorRange *range)
{
    *kick = 0;
    *range = (MotorRange){0, 0};
    return 0;
}

uint8_t rumble_level(Motor side, unsigned amplitude)
{
    Rumble *rumble = &rumble_state.rumble;
    uint8_t profile = rumble->profile;
    uint8_t level;
    if (side == MOTOR_LEFT) {
        if (!profile)
            return disable_channel(&rumble->kick[MOTOR_LEFT], &rumble->range[MOTOR_LEFT]);
        if (rumble_left_level(profile, amplitude, &level))
            return level;
    } else {
        if (!profile)
            return disable_channel(&rumble->kick[MOTOR_RIGHT], &rumble->range[MOTOR_RIGHT]);
        if (rumble_right_level(profile, amplitude, &level))
            return level;
    }
    /* An unknown profile leaves both channels untouched. */
    return side;
}
