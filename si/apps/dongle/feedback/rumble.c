#include "feedback/rumble.h"
#include "base/state.h"
#include "motors.h"
#include "settings/rumble_profile.h"
#include <stddef.h>

/* All times count calls of rumble_tick(). */
enum {
    /* A motor without a request runs on for this long. */
    QUIET_TICKS = 3,
    EXTEND_TICKS = 20,
    EXTEND_THRESHOLD = 4,
    EXTEND_STEP = 5,
    OVERRIDE_TICKS = 100
};
enum { FULL_REQUEST = 255 };

typedef struct {
    uint8_t minimum, maximum;
} MotorRange;

typedef struct {
    uint8_t kick[MOTOR_COUNT];
    uint8_t timeout[MOTOR_COUNT];
    uint8_t request[MOTOR_COUNT];
    uint8_t profile;
    MotorRange range[MOTOR_COUNT];
    uint8_t quiet[MOTOR_COUNT];
} Rumble;

typedef struct {
    uint8_t active;
    uint8_t reserved[3];
} MotorLatch;

_Static_assert(sizeof(MotorRange) == 2 && offsetof(MotorRange, maximum) == 1 &&
                   sizeof(MotorLatch) == 4 && offsetof(MotorLatch, active) == 0,
               "motor range and latch");
_Static_assert(sizeof(Rumble) == 13 && offsetof(Rumble, kick) == 0 &&
                   offsetof(Rumble, timeout) == 2 && offsetof(Rumble, request) == 4 &&
                   offsetof(Rumble, profile) == 6 && offsetof(Rumble, range) == 7 &&
                   offsetof(Rumble, quiet) == 11,
               "rumble state");

MODULE_STATE struct {
    Rumble rumble;
    uint8_t motors[MOTOR_COUNT];
    MotorLatch latch[MOTOR_COUNT];
    MotorLatch override;
} rumble_state;

/* A new request can replace the cache between publication and output.
 * Keep the computed level for this channel and sample only its partner. */
static void output(Motor motor, uint8_t level)
{
    if (motor == MOTOR_LEFT)
        motor_output(level, rumble_state.motors[MOTOR_RIGHT]);
    else
        motor_output(rumble_state.motors[MOTOR_LEFT], level);
}

static void stop(Motor motor)
{
    volatile Rumble *rumble = &rumble_state.rumble;
    uint8_t quiet = rumble->quiet[motor];
    if (quiet < QUIET_TICKS) {
        rumble->quiet[motor] = quiet + 1;
        return;
    }
    rumble_state.motors[motor] = 0;
    output(motor, 0);
    rumble_state.latch[motor].active = 0;
}

static void advance(Motor motor)
{
    volatile Rumble *rumble = &rumble_state.rumble;
    uint8_t kick = rumble->kick[motor];
    uint8_t request = 0;
    if (kick) {
        /* A concurrent request sees the quiet count clear on opposite
         * sides of the kick update for the two motors. */
        if (motor == MOTOR_LEFT)
            rumble->quiet[motor] = 0;
        uint8_t remaining = kick - 1;
        rumble->kick[motor] = remaining;
        if (motor == MOTOR_RIGHT)
            rumble->quiet[motor] = 0;
        if (remaining)
            return;
    } else {
        request = rumble->request[motor];
        if (!request) {
            stop(motor);
            return;
        }
        rumble->quiet[motor] = 0;
    }
    uint8_t minimum = rumble->range[motor].minimum;
    uint8_t maximum = rumble->range[motor].maximum;
    /* At kick expiry the range is sampled before the pending request. */
    if (kick)
        request = rumble->request[motor];
    uint8_t level = (uint8_t)(minimum + request * (maximum - minimum) / FULL_REQUEST);
    rumble_state.motors[motor] = level;
    output(motor, level);
}

void rumble_tick(void)
{
    Rumble *rumble = &rumble_state.rumble;
    if (!rumble->timeout[MOTOR_LEFT] && (rumble_state.override.active & 1))
        rumble_state.override.active = 0;
    advance(MOTOR_LEFT);
    advance(MOTOR_RIGHT);
    for (unsigned i = 0; i < MOTOR_COUNT; i++) {
        if (rumble->timeout[i] && !--rumble->timeout[i]) {
            rumble_state.motors[i] = 0;
            rumble->request[i] = 0;
            rumble->quiet[i] = 0;
            output(i, 0);
        }
    }
}

uint8_t rumble_profile(void)
{
    return rumble_state.rumble.profile;
}

void rumble_set_profile(uint8_t profile)
{
    rumble_state.rumble.profile = profile;
}

uint8_t rumble_motor(Motor side)
{
    return rumble_state.motors[side];
}

void rumble_set_motor(Motor side, uint8_t level)
{
    rumble_state.motors[side] = level;
}

uint8_t rumble_overridden(void)
{
    return rumble_state.override.active;
}

void rumble_set_timeout(Motor side, uint8_t ticks)
{
    rumble_state.rumble.timeout[side] = ticks;
}

void rumble_reset(void)
{
    Rumble *rumble = &rumble_state.rumble;
    for (unsigned i = 0; i < MOTOR_COUNT; ++i) {
        rumble->kick[i] = 0;
        rumble->timeout[i] = 0;
        rumble->request[i] = 0;
        rumble_state.latch[i].active = 0;
    }
    rumble_state.override.active = 0;
    rumble->profile = RUMBLE_DEFAULT;
}

void rumble_extend(Motor motor)
{
    Rumble *rumble = &rumble_state.rumble;
    if (!rumble->timeout[motor])
        rumble->timeout[motor] = EXTEND_TICKS;
    else if (rumble->timeout[motor] <= EXTEND_THRESHOLD && !rumble->kick[motor])
        rumble->timeout[motor] += EXTEND_STEP;
    rumble->request[motor] = FULL_REQUEST;
}

static uint8_t disable_channel(uint8_t *kick, MotorRange *range)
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

typedef struct {
    uint8_t low, medium, high, ticks;
} MotorKick;

/* A pending kick holds the fixed level even if the next request changes
 * amplitude. Once running, each motor uses its selected range instead. */
static uint8_t scale(Motor motor, unsigned amplitude, uint8_t minimum, uint8_t maximum,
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
    return minimum + amplitude * (maximum - minimum) / FULL_REQUEST;
}

static bool profile_level(Motor motor, MotorKick kick, uint8_t profile, unsigned amplitude,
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

/* The gamepad task advances the kick and timeout counters while the
 * Switch handlers and local override share the two motor requests. */
static void request(Motor motor, unsigned amplitude)
{
    volatile Rumble *rumble = &rumble_state.rumble;
    if (amplitude) {
        rumble_state.motors[motor] = rumble_level(motor, amplitude);
        rumble->request[motor] = amplitude;
        rumble_state.latch[motor].active = 1;
    } else {
        if (rumble_state.latch[motor].active)
            rumble_state.motors[motor] = rumble_level(motor, rumble->request[motor]);
        else
            rumble_state.motors[motor] = 0;
        rumble->request[motor] = 0;
    }
}

unsigned rumble_update(unsigned left, unsigned right)
{
    volatile Rumble *rumble = &rumble_state.rumble;
    rumble_state.motors[MOTOR_LEFT] = 0;
    rumble_state.motors[MOTOR_RIGHT] = 0;
    if (!rumble->profile) {
        rumble->request[MOTOR_LEFT] = 0;
        rumble->request[MOTOR_RIGHT] = 0;
        rumble->kick[MOTOR_LEFT] = 0;
        rumble->kick[MOTOR_RIGHT] = 0;
    } else {
        request(MOTOR_LEFT, left);
        request(MOTOR_RIGHT, right);
    }
    return motor_output(rumble_state.motors[MOTOR_LEFT], rumble_state.motors[MOTOR_RIGHT]);
}

unsigned rumble_override(unsigned amplitude)
{
    volatile Rumble *rumble = &rumble_state.rumble;
    if (amplitude) {
        rumble_state.override.active = 1;
        rumble->timeout[MOTOR_LEFT] = OVERRIDE_TICKS;
        rumble->timeout[MOTOR_RIGHT] = OVERRIDE_TICKS;
        rumble->request[MOTOR_LEFT] = amplitude;
        rumble->request[MOTOR_RIGHT] = amplitude;
        return rumble_update(amplitude, amplitude);
    }
    rumble_state.override.active = 0;
    rumble->timeout[MOTOR_LEFT] = 0;
    rumble->timeout[MOTOR_RIGHT] = 0;
    rumble_state.motors[MOTOR_LEFT] = 0;
    rumble_state.motors[MOTOR_RIGHT] = 0;
    rumble->request[MOTOR_LEFT] = 0;
    rumble->request[MOTOR_RIGHT] = 0;
    rumble_state.latch[MOTOR_LEFT].active = 0;
    rumble_state.latch[MOTOR_RIGHT].active = 0;
    return motor_output(rumble_state.motors[MOTOR_LEFT], rumble_state.motors[MOTOR_RIGHT]);
}
