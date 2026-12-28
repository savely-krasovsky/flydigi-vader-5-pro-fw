#include "input/motion.h"
#include "base/state.h"
#include "base/wire.h"
#include "input/sample.h"
#include "link/exchange.h"

MODULE_STATE struct {
    MotionReading current;
    MotionHistory history;
} motion_state;

/* SPI can refresh each IMU word between reads of the Main frame. */
int sample_gyro_x(void)
{
    const volatile MainSample *input = main_sample();
    return input->gyro[0];
}

/* The board and Main have opposite Y axes. Narrow after negation so
 * that the most negative sample still represents -32768. */
int sample_gyro_y(void)
{
    const volatile MainSample *input = main_sample();
    return (int16_t)-input->gyro[1];
}

int sample_gyro_z(void)
{
    const volatile MainSample *input = main_sample();
    return input->gyro[2];
}

int sample_accel_x(void)
{
    const volatile MainSample *input = main_sample();
    return input->accel[0];
}

int sample_accel_y(void)
{
    const volatile MainSample *input = main_sample();
    return (int16_t)-input->accel[1];
}

int sample_accel_z(void)
{
    const volatile MainSample *input = main_sample();
    return input->accel[2];
}

int motion_push(void)
{
    MotionReading *reading = &motion_state.current;
    reading->ax = sample_accel_x();
    reading->ay = sample_accel_y();
    reading->az = sample_accel_z();
    reading->gx = sample_gyro_x();
    reading->gy = sample_gyro_y();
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
    history->gyro[2][latest] = gz;
    return gz;
}

const MotionHistory *motion_history(void)
{
    return &motion_state.history;
}
