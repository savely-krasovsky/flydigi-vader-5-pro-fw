#include "profile/axis.h"
#include "reconstruction/ram.h"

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
    } while (root != previous && root != previous - 1 && root != previous + 1);
    return root - (root * root > square);
}

int8_t axis_clamp(int value)
{
    if (value > 127)
        return 127;
    if (value <= -127)
        value = -127;
    return value;
}

int8_t axis_normalize(unsigned index)
{
    MappingState *state = &controller.mapping;
    int x = state->x[index], y = state->y[index];
    int magnitude = axis_magnitude(x, y);
    int radius = magnitude <= FULL_TRAVEL ? FULL_TRAVEL : magnitude;
    int level = magnitude <= FULL_TRAVEL ? magnitude * SCALE / radius : 127;
    x = x * SCALE / radius;
    y = y * SCALE / radius;
    state->x[index] = axis_clamp(x);
    state->y[index] = axis_clamp(y);
    state->magnitude[index] = axis_clamp(level);

    /* The second pass uses the unclipped coordinates, including +128
     * at the positive travel limit. */
    int16_t dx = 0, dy = 0;
    int activity = 0;
    if (level > DEAD_ZONE) {
        int gain = (level - DEAD_ZONE) * GAIN;
        dx = x * gain / (level * SCALE);
        dy = y * gain / (level * SCALE);
        activity = axis_magnitude(dx, dy);
    }
    state->filtered_x[index] = axis_clamp(dx);
    state->filtered_y[index] = axis_clamp(dy);
    state->activity[index] = axis_clamp(activity);
    return state->activity[index];
}

unsigned axis_direction(int8_t x, int8_t y)
{
    int8_t horizontal = x < 0 ? -x : x;
    int8_t vertical = y < 0 ? -y : y;
    if (horizontal <= vertical)
        return y > 0 ? AXIS_DOWN : AXIS_UP;
    return x > 0 ? AXIS_RIGHT : AXIS_LEFT;
}

void axis_curve(int16_t *x, int16_t *y, int magnitude)
{
    if (magnitude < 1)
        return;
    int16_t gain = magnitude <= 63   ? magnitude / 2 + 6
                   : magnitude <= 99 ? magnitude - 26
                                     : 2 * magnitude - 126;
    *x = *x * gain / magnitude;
    *y = *y * gain / magnitude;
}

bool axis_limit(int ticks, int magnitude, int8_t *x, int8_t *y)
{
    if (ticks > 5)
        return false;
    int limit = ticks < 1 ? 0 : ticks == 1 ? 2 : ticks == 2 ? 16 : ticks == 3 ? 48 : 127;
    if (magnitude > limit) {
        *x = *x * limit / magnitude;
        *y = *y * limit / magnitude;
    }
    return true;
}
