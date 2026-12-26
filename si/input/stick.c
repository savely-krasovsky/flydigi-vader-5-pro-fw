#include "input/stick.h"
#include "input/sample.h"
#include "reconstruction/ram.h"

enum { LX, LY, RX, RY };

enum {
    WARMUP = 32,
    SAMPLE_IDLE = 1024,
    DEFAULT_CENTER = 4096,
    DEFAULT_RANGE = 1184,
    DEAD_ZONE = 160,
    END_TRAVEL = 512,
    MIDPOINT = 0x8000
};

uint16_t stick_average(const int16_t samples[STICK_SAMPLES])
{
    unsigned i = 0;
    int sum = 0;
    while (i < STICK_SAMPLES)
        sum += samples[i++];
    return sum / STICK_SAMPLES;
}

void stick_filter(void)
{
    /* The SI board has no local stick input. The original sampling path
     * feeds a fixed value into each channel before Main takes over. */
    controller.axes[LX] = SAMPLE_IDLE;
    controller.axes[LY] = SAMPLE_IDLE;
    controller.axes[RX] = SAMPLE_IDLE;
    controller.axes[RY] = SAMPLE_IDLE;

    unsigned index = controller.stick_index;
    controller.axis_history[LX][index] = controller.axes[LX];
    controller.axis_history[LY][index] = controller.axes[LY];
    controller.axis_history[RX][index] = controller.axes[RX];
    controller.axis_history[RY][index] = controller.axes[RY];

    controller.axes[LX] = stick_average(controller.axis_history[LX]);
    controller.axes[LY] = stick_average(controller.axis_history[LY]);
    controller.axes[RX] = stick_average(controller.axis_history[RX]);
    controller.axes[RY] = stick_average(controller.axis_history[RY]);
    controller.stick_index = (index + 1) % STICK_SAMPLES;
}

static void defaults(void)
{
    StickCalibration *sticks = &controller.sticks;
    for (unsigned axis = 0; axis < STICK_AXES; axis++) {
        unsigned center = SAMPLE_IDLE;
        if (center < DEFAULT_CENTER / 2 || center > DEFAULT_CENTER * 3 / 2)
            center = DEFAULT_CENTER;
        sticks->center[axis] = center;
        sticks->low[axis] = center - DEFAULT_RANGE;
        sticks->high[axis] = center + DEFAULT_RANGE;
    }
}

static uint16_t normalize(unsigned axis)
{
    StickCalibration *sticks = &controller.sticks;
    unsigned value = controller.axes[axis];
    int center = sticks->center[axis];
    if (value > (unsigned)center + DEAD_ZONE) {
        unsigned high = sticks->high[axis];
        if (value >= high) {
            if (!controller.sticks_calibrated && value >= high + END_TRAVEL)
                sticks->high[axis] = value - END_TRAVEL;
            return UINT16_MAX;
        }
        return MIDPOINT + (value - center - DEAD_ZONE) * INT16_MAX / (high - center - DEAD_ZONE);
    }
    if ((int)value < center - DEAD_ZONE) {
        unsigned low = sticks->low[axis];
        if (value <= low) {
            if (!controller.sticks_calibrated && value + END_TRAVEL <= low)
                sticks->low[axis] = value + END_TRAVEL;
            return 0;
        }
        return MIDPOINT - (center - DEAD_ZONE - value) * INT16_MAX / (center - DEAD_ZONE - low);
    }
    return MIDPOINT;
}

void stick_update(void)
{
    if (controller.stick_warmup < WARMUP) {
        controller.stick_warmup++;
        if (!controller.sticks_calibrated)
            defaults();
        stick_filter();
        for (unsigned axis = 0; axis < STICK_AXES; axis++) {
            controller.axes[axis] = MIDPOINT;
            controller.stick_bytes[axis] = MIDPOINT >> 8;
        }
        return;
    }

    stick_filter();
    for (unsigned axis = 0; axis < STICK_AXES; axis++) {
        uint16_t value = normalize(axis);
        if ((axis & 1) && value != MIDPOINT)
            value = ~value;
        controller.axes[axis] = value;
    }
    /* Calibration still tracks the local extrema, but reports use the
     * four axes from the latest Main frame. */
    controller.axes[LX] = sample_lx();
    controller.axes[LY] = sample_ly();
    controller.axes[RX] = sample_rx();
    controller.axes[RY] = sample_ry();
    for (unsigned axis = 0; axis < STICK_AXES; axis++)
        controller.stick_bytes[axis] = controller.axes[axis] >> 8;
}
