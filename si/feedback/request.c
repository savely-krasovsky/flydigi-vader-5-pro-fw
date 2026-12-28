#include "driver/motors.h"
#include "feedback/rumble.h"
#include "feedback/rumble_state.h"

/* The gamepad task advances the kick and timeout counters while the
 * Switch handlers and local override share the two motor requests. */
static inline void request(Motor motor, unsigned amplitude)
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
        rumble->timeout[MOTOR_LEFT] = 100;
        rumble->timeout[MOTOR_RIGHT] = 100;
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
