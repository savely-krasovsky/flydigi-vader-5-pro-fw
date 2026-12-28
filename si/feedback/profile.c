#include "feedback/rumble.h"
#include "feedback/rumble_state.h"

typedef struct {
    uint8_t low, medium, high, ticks;
} MotorKick;

/* A pending kick holds the fixed level even if the next request changes
 * amplitude. Once running, each motor uses its selected range instead. */
static inline uint8_t scale(Motor motor, unsigned amplitude, uint8_t minimum, uint8_t maximum,
                            uint8_t kick, uint8_t duration)
{
    Rumble *rumble = &rumble_state.rumble;
    rumble->range[motor].minimum = minimum;
    rumble->range[motor].maximum = maximum;
    if (rumble->kick[motor])
        return kick;
    if (!rumble_state.latch[motor].active) {
        rumble->kick[motor] = duration;
        return kick;
    }
    return minimum + amplitude * (maximum - minimum) / 255;
}

static inline bool profile_level(Motor motor, MotorKick kick, uint8_t profile, unsigned amplitude,
                                 uint8_t *level)
{
    switch (profile) {
        case RUMBLE_LOW:
            *level = scale(motor, amplitude, 25, 128, kick.low, kick.ticks);
            return true;
        case RUMBLE_MEDIUM:
            *level = scale(motor, amplitude, 25, 191, kick.medium, kick.ticks);
            return true;
        case RUMBLE_DEFAULT:
            *level = scale(motor, amplitude, 51, 254, 204, kick.ticks);
            return true;
        case RUMBLE_HIGH:
            *level = scale(motor, amplitude, 76, 255, kick.high, kick.ticks);
            return true;
        default:
            return false;
    }
}

bool rumble_left_level(uint8_t profile, unsigned amplitude, uint8_t *level)
{
    const MotorKick kick = {.low = 178, .medium = 204, .high = 255, .ticks = 10};
    return profile_level(MOTOR_LEFT, kick, profile, amplitude, level);
}

bool rumble_right_level(uint8_t profile, unsigned amplitude, uint8_t *level)
{
    const MotorKick kick = {.low = 153, .medium = 153, .high = 204, .ticks = 5};
    return profile_level(MOTOR_RIGHT, kick, profile, amplitude, level);
}
