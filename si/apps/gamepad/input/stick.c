#include "input/stick.h"
#include "base/state.h"
#include "input/sample.h"
#include "records.h"
#include "state/mode_state.h"
#include <stddef.h>

MODULE_STATE struct {
    uint8_t warmup;
    uint8_t calibrated;
    uint8_t index;
    uint16_t axes[STICK_AXES];
    uint8_t bytes[STICK_AXES];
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
    stick_state.axes[LX] = SAMPLE_IDLE;
    stick_state.axes[LY] = SAMPLE_IDLE;
    stick_state.axes[RX] = SAMPLE_IDLE;
    stick_state.axes[RY] = SAMPLE_IDLE;
    unsigned index = stick_state.index;
    stick_state.history[LX][index] = (int16_t)stick_state.axes[LX];
    stick_state.history[LY][index] = (int16_t)stick_state.axes[LY];
    stick_state.history[RX][index] = (int16_t)stick_state.axes[RX];
    stick_state.history[RY][index] = (int16_t)stick_state.axes[RY];
    stick_state.axes[LX] = stick_average(stick_state.history[LX]);
    stick_state.axes[LY] = stick_average(stick_state.history[LY]);
    stick_state.axes[RX] = stick_average(stick_state.history[RX]);
    stick_state.axes[RY] = stick_average(stick_state.history[RY]);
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
    unsigned value = stick_state.axes[axis];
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
            stick_state.axes[axis] = high;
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
            stick_state.axes[axis] = low;
            return 0;
        }
        unsigned scaled = (lower - value) * INT16_MAX / (lower - low);
        if (scaled > INT16_MAX)
            scaled = INT16_MAX;
        stick_state.axes[axis] = scaled;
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
        stick_state.axes[LX] = MIDPOINT;
        stick_state.axes[LY] = MIDPOINT;
        stick_state.axes[RX] = MIDPOINT;
        stick_state.axes[RY] = MIDPOINT;
        stick_state.bytes[LX] = MIDPOINT >> 8;
        stick_state.bytes[LY] = MIDPOINT >> 8;
        stick_state.bytes[RX] = MIDPOINT >> 8;
        stick_state.bytes[RY] = MIDPOINT >> 8;
        return;
    }

    stick_filter();
    for (unsigned axis = 0; axis < STICK_AXES; ++axis)
        stick_state.axes[axis] = normalize(axis);
    if (stick_state.axes[LY] != MIDPOINT)
        stick_state.axes[LY] = ~stick_state.axes[LY];
    if (stick_state.axes[RY] != MIDPOINT)
        stick_state.axes[RY] = ~stick_state.axes[RY];

    /* Calibration still tracks the local extrema, but reports use the
     * four axes from the latest Main frame. */
    stick_state.axes[LX] = sample_lx();
    stick_state.axes[LY] = sample_ly();
    stick_state.axes[RX] = sample_rx();
    stick_state.axes[RY] = sample_ry();
    stick_state.bytes[LX] = stick_state.axes[LX] >> 8;
    stick_state.bytes[LY] = stick_state.axes[LY] >> 8;
    stick_state.bytes[RX] = stick_state.axes[RX] >> 8;
    stick_state.bytes[RY] = stick_state.axes[RY] >> 8;
}

const uint16_t *stick_axes(void)
{
    return stick_state.axes;
}

const uint8_t *stick_bytes(void)
{
    return stick_state.bytes;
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
