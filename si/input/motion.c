#include "input/motion.h"
#include "input/sample.h"
#include "reconstruction/ram.h"

int motion_push(void)
{
    MotionReading *reading = &controller.motion;
    reading->ax = sample_accel_x();
    reading->ay = sample_accel_y();
    reading->az = sample_accel_z();
    reading->gx = sample_gyro_x();
    reading->gy = sample_gyro_y();
    int gz = sample_gyro_z();

    MotionHistory *history = &controller.history;
    for (unsigned i = 0; i < MOTION_SAMPLES - 1; i++) {
        for (unsigned axis = 0; axis < MOTION_AXES; axis++) {
            history->accel[axis][i] = history->accel[axis][i + 1];
            history->gyro[axis][i] = history->gyro[axis][i + 1];
        }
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

static inline void put_axis(uint8_t *out, uint16_t value)
{
    out[0] = value;
    out[1] = value >> 8;
}

/* Switch reports put the oldest sample first. The first axis starts
 * at an odd address, so write each halfword as two bytes. */
void motion_pack(uint8_t *report)
{
    enum { IMU_OFFSET = 23 };
    uint8_t *out = report + IMU_OFFSET;
    const MotionHistory *history = &controller.history;
    for (unsigned i = 0; i < MOTION_SAMPLES; i++) {
        for (unsigned axis = 0; axis < MOTION_AXES; axis++, out += 2)
            put_axis(out, history->accel[axis][i]);
        for (unsigned axis = 0; axis < MOTION_AXES; axis++, out += 2)
            put_axis(out, history->gyro[axis][i]);
    }
}
