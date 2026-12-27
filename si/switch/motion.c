#include "input/motion.h"
#include "reconstruction/ram.h"

#pragma code_seg(".text.switch.reports")

static inline void put_axis(uint8_t *out, uint16_t value)
{
    out[0] = value;
    out[1] = value >> 8;
}

static inline void put_sample(uint8_t *out, const MotionHistory *history, unsigned index)
{
    put_axis(out, history->accel[0][index]);
    put_axis(out + 2, history->accel[1][index]);
    put_axis(out + 4, history->accel[2][index]);
    put_axis(out + 6, history->gyro[0][index]);
    put_axis(out + 8, history->gyro[1][index]);
    put_axis(out + 10, history->gyro[2][index]);
}

/* Switch reports put the oldest sample first. The first axis starts
 * at an odd address, so write each halfword as two bytes. */
void motion_pack(uint8_t *report)
{
    enum { IMU_OFFSET = 23 };
    uint8_t *out = report + IMU_OFFSET;
    const MotionHistory *history = &controller.history;
    put_sample(out, history, 0);
    put_sample(out + 12, history, 1);
    put_sample(out + 24, history, 2);
}
