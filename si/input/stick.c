#include "input/stick.h"
#include "input/sample.h"
#include "reconstruction/ram.h"

/* The SPI receive IRQ can replace the Main frame between axis reads.
 * Repeat the same eight bits in both halves of the 16-bit range. */
unsigned sample_lx(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = input->lx;
    return axis | (axis << 8);
}

unsigned sample_ly(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = 255 - input->ly;
    return axis | (axis << 8);
}

unsigned sample_rx(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = input->rx;
    return axis | (axis << 8);
}

unsigned sample_ry(void)
{
    const volatile MainSample *input = &controller.sample;
    unsigned axis = 255 - input->ry;
    return axis | (axis << 8);
}

/* All six calls within this input module are short. Retain the module
 * boundary when LTO splits unrelated functions into their own sections. */
#pragma code_seg(".text.input.stick")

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
    /* Sample all four centers before discarding outliers. */
    sticks->center[LX] = SAMPLE_IDLE;
    sticks->center[LY] = SAMPLE_IDLE;
    sticks->center[RX] = SAMPLE_IDLE;
    sticks->center[RY] = SAMPLE_IDLE;
    for (unsigned axis = 0; axis < STICK_AXES; ++axis) {
        unsigned center = sticks->center[axis];
        if (center < DEFAULT_CENTER / 2 || center > DEFAULT_CENTER * 3 / 2)
            sticks->center[axis] = DEFAULT_CENTER;
    }
    for (unsigned axis = 0; axis < STICK_AXES; ++axis) {
        sticks->low[axis] = sticks->center[axis] - DEFAULT_RANGE;
        sticks->high[axis] = sticks->center[axis] + DEFAULT_RANGE;
    }
}

/* Track travel beyond a learned endpoint only on an uncalibrated pad.
 * The local sample is clipped in place before conversion to report units. */
static uint16_t normalize(unsigned axis)
{
    StickCalibration *sticks = &controller.sticks;
    unsigned value = controller.axes[axis];
    int center = sticks->center[axis];
    unsigned upper = center + DEAD_ZONE;
    int lower = center - DEAD_ZONE;
    if (value > upper) {
        unsigned high = sticks->high[axis];
        if (value >= high + END_TRAVEL) {
            if (!controller.sticks_calibrated)
                sticks->high[axis] = value - END_TRAVEL;
            return UINT16_MAX;
        }
        if (value >= high) {
            controller.axes[axis] = high;
            return UINT16_MAX;
        }
        unsigned scaled = (value - upper) * INT16_MAX / (high - upper);
        return MIDPOINT + (scaled > INT16_MAX ? INT16_MAX : scaled);
    }
    if ((int)value < lower) {
        unsigned low = sticks->low[axis];
        if (value + END_TRAVEL <= low) {
            if (!controller.sticks_calibrated)
                sticks->low[axis] = value + END_TRAVEL;
            return 0;
        }
        if (value <= low) {
            controller.axes[axis] = low;
            return 0;
        }
        unsigned scaled = (lower - value) * INT16_MAX / (lower - low);
        if (scaled > INT16_MAX)
            scaled = INT16_MAX;
        controller.axes[axis] = scaled;
        return MIDPOINT - scaled;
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
        controller.axes[LX] = MIDPOINT;
        controller.axes[LY] = MIDPOINT;
        controller.axes[RX] = MIDPOINT;
        controller.axes[RY] = MIDPOINT;
        controller.stick_bytes[LX] = MIDPOINT >> 8;
        controller.stick_bytes[LY] = MIDPOINT >> 8;
        controller.stick_bytes[RX] = MIDPOINT >> 8;
        controller.stick_bytes[RY] = MIDPOINT >> 8;
        return;
    }

    stick_filter();
    for (unsigned axis = 0; axis < STICK_AXES; ++axis)
        controller.axes[axis] = normalize(axis);
    if (controller.axes[LY] != MIDPOINT)
        controller.axes[LY] = ~controller.axes[LY];
    if (controller.axes[RY] != MIDPOINT)
        controller.axes[RY] = ~controller.axes[RY];

    /* Calibration still tracks the local extrema, but reports use the
     * four axes from the latest Main frame. */
    controller.axes[LX] = sample_lx();
    controller.axes[LY] = sample_ly();
    controller.axes[RX] = sample_rx();
    controller.axes[RY] = sample_ry();
    controller.stick_bytes[LX] = controller.axes[LX] >> 8;
    controller.stick_bytes[LY] = controller.axes[LY] >> 8;
    controller.stick_bytes[RX] = controller.axes[RX] >> 8;
    controller.stick_bytes[RY] = controller.axes[RY] >> 8;
}

#pragma code_seg()
