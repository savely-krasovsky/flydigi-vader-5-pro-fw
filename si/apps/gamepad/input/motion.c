#include "apps/gamepad/input/motion.h"
#include "base/state.h"
#include "apps/gamepad/input/sample.h"

MODULE_STATE struct {
    MotionReading current;
    MotionHistory history;
} motion_state;

int motion_push(void)
{
    MotionReading *reading = &motion_state.current;
    reading->ax = (int16_t)sample_accel_x();
    reading->ay = (int16_t)sample_accel_y();
    reading->az = (int16_t)sample_accel_z();
    reading->gx = (int16_t)sample_gyro_x();
    reading->gy = (int16_t)sample_gyro_y();
    int gz = sample_gyro_z();

    MotionHistory *history = &motion_state.history;
    for (unsigned i = 0; i < MOTION_SAMPLES - 1; i++) {
        history->accel[0][i] = history->accel[0][i + 1];
        history->accel[1][i] = history->accel[1][i + 1];
        history->accel[2][i] = history->accel[2][i + 1];
        history->gyro[0][i] = history->gyro[0][i + 1];
        history->gyro[1][i] = history->gyro[1][i + 1];
        history->gyro[2][i] = history->gyro[2][i + 1];
    }
    unsigned latest = MOTION_SAMPLES - 1;
    history->accel[0][latest] = reading->ax;
    history->accel[1][latest] = reading->ay;
    history->accel[2][latest] = reading->az;
    history->gyro[0][latest] = reading->gx;
    history->gyro[1][latest] = reading->gy;
    history->gyro[2][latest] = (int16_t)gz;
    return gz;
}

const MotionHistory *motion_history(void)
{
    return &motion_state.history;
}
