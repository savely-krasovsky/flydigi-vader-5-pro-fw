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

static void request(Motor motor, unsigned amplitude)
{
    Rumble *rumble = &controller.rumble;
    if (amplitude) {
        controller.motors[motor] = rumble_level(motor, amplitude);
        controller.motor[motor].active = 1;
    } else if (controller.motor[motor].active) {
        controller.motors[motor] = rumble_level(motor, rumble->request[motor]);
    }
    rumble->request[motor] = amplitude;
}

static unsigned output(void)
{
    return motor_output(controller.motors[MOTOR_LEFT], controller.motors[MOTOR_RIGHT]);
}

unsigned rumble_update(unsigned left, unsigned right)
{
    Rumble *rumble = &controller.rumble;
    controller.motors[MOTOR_LEFT] = controller.motors[MOTOR_RIGHT] = 0;
    if (!rumble->profile) {
        rumble->request[MOTOR_LEFT] = rumble->request[MOTOR_RIGHT] = 0;
        rumble->kick[MOTOR_LEFT] = rumble->kick[MOTOR_RIGHT] = 0;
    } else {
        request(MOTOR_LEFT, left);
        request(MOTOR_RIGHT, right);
    }
    return output();
}

unsigned rumble_override(unsigned amplitude)
{
    Rumble *rumble = &controller.rumble;
    if (amplitude) {
        controller.rumble_override = 1;
        rumble->timeout[MOTOR_LEFT] = rumble->timeout[MOTOR_RIGHT] = 100;
        rumble->request[MOTOR_LEFT] = rumble->request[MOTOR_RIGHT] = amplitude;
        return rumble_update(amplitude, amplitude);
    }
    controller.rumble_override = 0;
    for (unsigned i = 0; i < MOTOR_COUNT; i++) {
        rumble->timeout[i] = 0;
        controller.motors[i] = 0;
        rumble->request[i] = 0;
        controller.motor[i].active = 0;
    }
    return output();
}

static void advance(Motor motor)
{
    Rumble *rumble = &controller.rumble;
    if (rumble->kick[motor]) {
        rumble->quiet[motor] = 0;
        if (--rumble->kick[motor])
            return;
    } else if (rumble->request[motor]) {
        rumble->quiet[motor] = 0;
    } else {
        if (rumble->quiet[motor] < 3)
            rumble->quiet[motor]++;
        else {
            controller.motors[motor] = 0;
            output();
            controller.motor[motor].active = 0;
        }
        return;
    }
    MotorRange range = rumble->range[motor];
    controller.motors[motor] =
        range.minimum + rumble->request[motor] * (range.maximum - range.minimum) / 255;
    output();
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
            output();
        }
    }
}
