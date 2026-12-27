#include "feedback/rumble.h"
#include "driver/motors.h"
#include "reconstruction/ram.h"

/* The gamepad task advances the kick and timeout counters while the
 * Switch handlers and local override share the two motor requests. */
static inline void request(Motor motor, unsigned amplitude)
{
    volatile Rumble *rumble = &controller.rumble;
    if (amplitude) {
        controller.motors[motor] = rumble_level(motor, amplitude);
        rumble->request[motor] = amplitude;
        controller.motor[motor].active = 1;
    } else {
        if (controller.motor[motor].active)
            controller.motors[motor] = rumble_level(motor, rumble->request[motor]);
        else
            controller.motors[motor] = 0;
        rumble->request[motor] = 0;
    }
}

unsigned rumble_update(unsigned left, unsigned right)
{
    volatile Rumble *rumble = &controller.rumble;
    controller.motors[MOTOR_LEFT] = 0;
    controller.motors[MOTOR_RIGHT] = 0;
    if (!rumble->profile) {
        rumble->request[MOTOR_LEFT] = 0;
        rumble->request[MOTOR_RIGHT] = 0;
        rumble->kick[MOTOR_LEFT] = 0;
        rumble->kick[MOTOR_RIGHT] = 0;
    } else {
        request(MOTOR_LEFT, left);
        request(MOTOR_RIGHT, right);
    }
    return motor_output(controller.motors[MOTOR_LEFT], controller.motors[MOTOR_RIGHT]);
}

unsigned rumble_override(unsigned amplitude)
{
    volatile Rumble *rumble = &controller.rumble;
    if (amplitude) {
        controller.rumble_override.active = 1;
        rumble->timeout[MOTOR_LEFT] = 100;
        rumble->timeout[MOTOR_RIGHT] = 100;
        rumble->request[MOTOR_LEFT] = amplitude;
        rumble->request[MOTOR_RIGHT] = amplitude;
        return rumble_update(amplitude, amplitude);
    }
    controller.rumble_override.active = 0;
    rumble->timeout[MOTOR_LEFT] = 0;
    rumble->timeout[MOTOR_RIGHT] = 0;
    controller.motors[MOTOR_LEFT] = 0;
    controller.motors[MOTOR_RIGHT] = 0;
    rumble->request[MOTOR_LEFT] = 0;
    rumble->request[MOTOR_RIGHT] = 0;
    controller.motor[MOTOR_LEFT].active = 0;
    controller.motor[MOTOR_RIGHT].active = 0;
    return motor_output(controller.motors[MOTOR_LEFT], controller.motors[MOTOR_RIGHT]);
}
