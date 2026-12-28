#include "feedback/rumble.h"
#include "driver/motors.h"
#include "feedback/rumble_state.h"
#include <stddef.h>

RumbleState rumble_state;

/* A new request can replace the cache between publication and output.
 * Keep the computed level for this channel and sample only its partner. */
static inline void output(Motor motor, uint8_t level)
{
    if (motor == MOTOR_LEFT)
        motor_output(level, rumble_state.motors[MOTOR_RIGHT]);
    else
        motor_output(rumble_state.motors[MOTOR_LEFT], level);
}

static inline void advance(Motor motor)
{
    volatile Rumble *rumble = &rumble_state.rumble;
    uint8_t kick = rumble->kick[motor];
    uint8_t request;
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
    } else if ((request = rumble->request[motor]) != 0) {
        rumble->quiet[motor] = 0;
    } else {
        uint8_t quiet = rumble->quiet[motor];
        if (quiet < 3)
            rumble->quiet[motor] = quiet + 1;
        else {
            rumble_state.motors[motor] = 0;
            output(motor, 0);
            rumble_state.latch[motor].active = 0;
        }
        return;
    }
    uint8_t minimum = rumble->range[motor].minimum;
    uint8_t maximum = rumble->range[motor].maximum;
    /* At kick expiry the range is sampled before the pending request. */
    if (kick)
        request = rumble->request[motor];
    uint8_t level = minimum + request * (maximum - minimum) / 255;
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

/* Keep a motor of the console running while its packets arrive. */
void rumble_extend(Motor motor)
{
    Rumble *rumble = &rumble_state.rumble;
    if (!rumble->timeout[motor])
        rumble->timeout[motor] = 20;
    else if (rumble->timeout[motor] <= 4 && !rumble->kick[motor])
        rumble->timeout[motor] += 5;
    rumble->request[motor] = 255;
}
