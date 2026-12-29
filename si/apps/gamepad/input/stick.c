#include "apps/gamepad/input/stick.h"
#include "base/state.h"
#include "apps/gamepad/input/pad_input.h"
#include "apps/gamepad/input/sample.h"
#include "apps/gamepad/include/records.h"
#include "apps/gamepad/state/mode_state.h"
#include <stddef.h>

MODULE_STATE struct {
    uint8_t warmup;
    uint8_t calibrated;
    uint8_t index;
    StickCalibration calibration;
    int16_t history[STICK_AXES][STICK_SAMPLES];
} stick_state;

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
    /* The SI board has no local stick input. The sampling path
     * feeds a fixed value into each channel before Main takes over. */
    pad_input.axes[LX] = SAMPLE_IDLE;
    pad_input.axes[LY] = SAMPLE_IDLE;
    pad_input.axes[RX] = SAMPLE_IDLE;
    pad_input.axes[RY] = SAMPLE_IDLE;
    unsigned index = stick_state.index;
    stick_state.history[LX][index] = (int16_t)pad_input.axes[LX];
    stick_state.history[LY][index] = (int16_t)pad_input.axes[LY];
    stick_state.history[RX][index] = (int16_t)pad_input.axes[RX];
    stick_state.history[RY][index] = (int16_t)pad_input.axes[RY];
    pad_input.axes[LX] = stick_average(stick_state.history[LX]);
    pad_input.axes[LY] = stick_average(stick_state.history[LY]);
    pad_input.axes[RX] = stick_average(stick_state.history[RX]);
    pad_input.axes[RY] = stick_average(stick_state.history[RY]);
    stick_state.index = (index + 1) % STICK_SAMPLES;
}

static void defaults(void)
{
    StickCalibration *sticks = &stick_state.calibration;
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
    StickCalibration *sticks = &stick_state.calibration;
    unsigned value = pad_input.axes[axis];
    int center = sticks->center[axis];
    unsigned upper = center + DEAD_ZONE;
    int lower = center - DEAD_ZONE;
    if (value > upper) {
        unsigned high = sticks->high[axis];
        if (value >= high + END_TRAVEL) {
            if (!stick_state.calibrated)
                sticks->high[axis] = value - END_TRAVEL;
            return UINT16_MAX;
        }
        if (value >= high) {
            pad_input.axes[axis] = high;
            return UINT16_MAX;
        }
        unsigned scaled = (value - upper) * INT16_MAX / (high - upper);
        return MIDPOINT + (scaled > INT16_MAX ? INT16_MAX : scaled);
    }
    if ((int)value < lower) {
        unsigned low = sticks->low[axis];
        if (value + END_TRAVEL <= low) {
            if (!stick_state.calibrated)
                sticks->low[axis] = value + END_TRAVEL;
            return 0;
        }
        if (value <= low) {
            pad_input.axes[axis] = low;
            return 0;
        }
        unsigned scaled = (lower - value) * INT16_MAX / (lower - low);
        if (scaled > INT16_MAX)
            scaled = INT16_MAX;
        pad_input.axes[axis] = scaled;
        return MIDPOINT - scaled;
    }
    return MIDPOINT;
}

void stick_update(void)
{
    if (stick_state.warmup < WARMUP) {
        stick_state.warmup++;
        if (!stick_state.calibrated)
            defaults();
        stick_filter();
        pad_input.axes[LX] = MIDPOINT;
        pad_input.axes[LY] = MIDPOINT;
        pad_input.axes[RX] = MIDPOINT;
        pad_input.axes[RY] = MIDPOINT;
        pad_input.stick_bytes[LX] = MIDPOINT >> 8;
        pad_input.stick_bytes[LY] = MIDPOINT >> 8;
        pad_input.stick_bytes[RX] = MIDPOINT >> 8;
        pad_input.stick_bytes[RY] = MIDPOINT >> 8;
        return;
    }

    stick_filter();
    for (unsigned axis = 0; axis < STICK_AXES; ++axis)
        pad_input.axes[axis] = normalize(axis);
    if (pad_input.axes[LY] != MIDPOINT)
        pad_input.axes[LY] = ~pad_input.axes[LY];
    if (pad_input.axes[RY] != MIDPOINT)
        pad_input.axes[RY] = ~pad_input.axes[RY];

    /* Calibration still tracks the local extrema, but reports use the
     * four axes from the latest Main frame. */
    pad_input.axes[LX] = sample_lx();
    pad_input.axes[LY] = sample_ly();
    pad_input.axes[RX] = sample_rx();
    pad_input.axes[RY] = sample_ry();
    pad_input.stick_bytes[LX] = pad_input.axes[LX] >> 8;
    pad_input.stick_bytes[LY] = pad_input.axes[LY] >> 8;
    pad_input.stick_bytes[RX] = pad_input.axes[RX] >> 8;
    pad_input.stick_bytes[RY] = pad_input.axes[RY] >> 8;
}

typedef struct {
    uint8_t signature, header[25];
    uint8_t center[STICK_AXES][2], low[STICK_AXES][2], high[STICK_AXES][2];
    uint8_t tail[4];
} StickRecord;

_Static_assert(sizeof(StickRecord) == 54 && offsetof(StickRecord, center) == 26,
               "stored stick calibration");

static void restore_calibration(const uint8_t data[sizeof(StickRecord)])
{
    if (data[offsetof(StickRecord, signature)] == MODE_SIGNATURE) {
        for (unsigned i = 0; i < STICK_AXES; i++) {
            const uint8_t *center = data + offsetof(StickRecord, center) + 2 * i;
            stick_state.calibration.center[i] = center[0] | (center[1] << 8);
            const uint8_t *low = data + offsetof(StickRecord, low) + 2 * i;
            stick_state.calibration.low[i] = low[0] | (low[1] << 8);
            const uint8_t *high = data + offsetof(StickRecord, high) + 2 * i;
            stick_state.calibration.high[i] = high[0] | (high[1] << 8);
        }
        stick_state.calibrated = 1;
    } else {
        stick_state.calibrated = 0;
    }
}

void stick_load_calibration(void)
{
    uint8_t record[sizeof(StickRecord)];
    records_read(RECORD_STICK_CALIBRATION, record, sizeof record);
    restore_calibration(record);
    stick_state.warmup = 0;
}
