#include "feedback/rumble.h"
#include "driver/motors.h"
#include "reconstruction/ram.h"

/* The first request gives a fixed kick. Subsequent requests interpolate
 * within the chosen profile until the channel has been quiet for four ticks. */
uint8_t rumble_level(Motor side, unsigned amplitude)
{
    Rumble *rumble = &controller.rumble;
    Motor motor = side == MOTOR_LEFT ? MOTOR_LEFT : MOTOR_RIGHT;
    MotorRange range;
    uint8_t kick;
    switch (rumble->profile) {
        case 0:
            rumble->kick[motor] = 0;
            rumble->range[motor] = (MotorRange){0, 0};
            return 0;
        case RUMBLE_LOW:
            range = (MotorRange){25, 128};
            kick = motor == MOTOR_LEFT ? 178 : 153;
            break;
        case RUMBLE_MEDIUM:
            range = (MotorRange){25, 191};
            kick = motor == MOTOR_LEFT ? 204 : 153;
            break;
        case RUMBLE_DEFAULT:
            range = (MotorRange){51, 254};
            kick = 204;
            break;
        case RUMBLE_HIGH:
            range = (MotorRange){76, 255};
            kick = motor == MOTOR_LEFT ? 255 : 204;
            break;
        default:
            return side;
    }
    rumble->range[motor] = range;
    if (!rumble->kick[motor]) {
        if (controller.motor[motor].active)
            return range.minimum + amplitude * (range.maximum - range.minimum) / 255;
        rumble->kick[motor] = motor == MOTOR_LEFT ? 10 : 5;
    }
    return kick;
}

/* A new request can replace the cache between publication and output.
 * Keep the computed level for this channel and sample only its partner. */
static void output(Motor motor, uint8_t level)
{
    if (motor == MOTOR_LEFT)
        motor_output(level, controller.motors[MOTOR_RIGHT]);
    else
        motor_output(controller.motors[MOTOR_LEFT], level);
}

static void advance(Motor motor)
{
    volatile Rumble *rumble = &controller.rumble;
    uint8_t kick = rumble->kick[motor];
    uint8_t request;
    if (kick) {
        /* A concurrent request sees the quiet count clear on opposite
         * sides of the kick update for the two motors. */
        if (motor == MOTOR_LEFT)
            rumble->quiet[motor] = 0;
        rumble->kick[motor] = kick - 1;
        if (motor == MOTOR_RIGHT)
            rumble->quiet[motor] = 0;
        if (kick > 1)
            return;
    } else if ((request = rumble->request[motor]) != 0) {
        rumble->quiet[motor] = 0;
    } else {
        uint8_t quiet = rumble->quiet[motor];
        if (quiet < 3)
            rumble->quiet[motor] = quiet + 1;
        else {
            controller.motors[motor] = 0;
            output(motor, 0);
            controller.motor[motor].active = 0;
        }
        return;
    }
    uint8_t minimum = rumble->range[motor].minimum;
    uint8_t maximum = rumble->range[motor].maximum;
    /* At kick expiry the range is sampled before the pending request. */
    if (kick)
        request = rumble->request[motor];
    uint8_t level = minimum + request * (maximum - minimum) / 255;
    controller.motors[motor] = level;
    output(motor, level);
}

void rumble_tick(void)
{
    Rumble *rumble = &controller.rumble;
    if (!rumble->timeout[MOTOR_LEFT] && (controller.rumble_override & 1))
        controller.rumble_override = 0;
    advance(MOTOR_LEFT);
    advance(MOTOR_RIGHT);
    for (unsigned i = 0; i < MOTOR_COUNT; i++) {
        if (rumble->timeout[i] && !--rumble->timeout[i]) {
            controller.motors[i] = 0;
            rumble->request[i] = 0;
            rumble->quiet[i] = 0;
            output(i, 0);
        }
    }
}
