#include "apps/gamepad/switch/motion.h"
#include "apps/gamepad/input/motion.h"
#include "include_lib/btstack/hid_input.h"
#include "apps/gamepad/switch/report.h"

static void put_axis(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
}

static void put_sample(uint8_t *out, const MotionHistory *history, unsigned index)
{
    put_axis(out, (uint16_t)history->accel[0][index]);
    put_axis(out + 2, (uint16_t)history->accel[1][index]);
    put_axis(out + 4, (uint16_t)history->accel[2][index]);
    put_axis(out + 6, (uint16_t)history->gyro[0][index]);
    put_axis(out + 8, (uint16_t)history->gyro[1][index]);
    put_axis(out + 10, (uint16_t)history->gyro[2][index]);
}

/* Switch reports put the oldest sample first. The first axis starts
 * at an odd address, so write each halfword as two bytes. */
void motion_pack(uint8_t *report)
{
    enum { SAMPLE_BYTES = MOTION_AXES * 2 * sizeof(int16_t) };
    uint8_t *out = report + sizeof(HidInputHeader) + offsetof(SwitchReport, motion);
    const MotionHistory *history = motion_history();
    put_sample(out, history, 0);
    put_sample(out + SAMPLE_BYTES, history, 1);
    put_sample(out + 2 * SAMPLE_BYTES, history, 2);
}
