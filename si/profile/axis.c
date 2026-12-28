#include "profile/axis.h"
#include "profile/mapper.h"
#include "profile/mapping.h"

enum { FULL_TRAVEL = 115, DEAD_ZONE = 30, SCALE = 128, GAIN = 168 };

int16_t axis_magnitude(int16_t x, int16_t y)
{
    if (!x && !y)
        return 0;
    uint32_t square = (uint32_t)(x * x) + (uint32_t)(y * y);
    if (!(square & INT32_MAX))
        return 0;
    if ((square & INT32_MAX) == 1)
        return 1;

    /* Integer Newton iteration can alternate between adjacent roots. */
    uint32_t root = square / 2, previous;
    do {
        previous = root;
        root = (square / previous + previous) / 2;
    } while (root != previous + 1 && root != previous && root != previous - 1);
    return root - (root * root > square);
}

int8_t axis_clamp(int16_t value)
{
    if (value > 127)
        return 127;
    if (value < -127)
        return -127;
    return value;
}

int8_t axis_normalize(unsigned index)
{
    MappingState *state = &mapper.state;
    int16_t x = state->x[index], y = state->y[index];
    int magnitude = axis_magnitude(x, y);
    int scaled_x = x * SCALE, scaled_y = y * SCALE;
    int radius = magnitude;
    int16_t level;
    if (magnitude <= FULL_TRAVEL) {
        level = magnitude * SCALE / FULL_TRAVEL;
        radius = FULL_TRAVEL;
    } else {
        level = 127;
    }
    x = scaled_x / radius;
    y = scaled_y / radius;
    state->x[index] = axis_clamp(x);
    state->y[index] = axis_clamp(y);
    state->magnitude[index] = axis_clamp(level);

    /* The second pass uses the unclipped coordinates, including +128
     * at the positive travel limit. */
    int8_t filtered_x = 0, filtered_y = 0, activity = 0;
    if (level > DEAD_ZONE) {
        int gain = (level - DEAD_ZONE) * GAIN;
        int16_t dx = x * gain / (level * SCALE);
        int16_t dy = y * gain / (level * SCALE);
        int16_t length = axis_magnitude(dx, dy);
        filtered_x = axis_clamp(dx);
        filtered_y = axis_clamp(dy);
        activity = axis_clamp(length);
    }
    state->filtered_x[index] = filtered_x;
    state->filtered_y[index] = filtered_y;
    state->activity[index] = activity;
    return state->activity[index];
}
