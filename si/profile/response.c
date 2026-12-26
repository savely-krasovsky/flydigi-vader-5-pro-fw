#include "profile/axis.h"

unsigned axis_direction(int8_t x, int8_t y)
{
    int8_t horizontal = x < 0 ? -x : x;
    int8_t vertical = y < 0 ? -y : y;
    if (horizontal <= vertical)
        return y > 0 ? AXIS_DOWN : AXIS_UP;
    return x > 0 ? AXIS_RIGHT : AXIS_LEFT;
}

void axis_curve(int16_t *x, int16_t *y, int16_t magnitude)
{
    if (magnitude < 1)
        return;
    int16_t gain;
    if (magnitude <= 63)
        gain = magnitude / 2 + 6;
    else if (magnitude <= 99)
        gain = magnitude - 26;
    else
        gain = 2 * magnitude - 126;
    *x = *x * gain / magnitude;
    *y = *y * gain / magnitude;
}

bool axis_limit(int ticks, int16_t magnitude, int8_t *x, int8_t *y)
{
    if (ticks > 5)
        return false;
    /* Snapshot both coordinates before writing back the scaled pair. */
    int8_t dx = *x, dy = *y;
    int limit;
    if (ticks < 1)
        limit = 0;
    else if (ticks < 2)
        limit = 2;
    else if (ticks < 3)
        limit = 16;
    else if (ticks < 4)
        limit = 48;
    else
        limit = 127;
    if (magnitude > limit) {
        *x = dx * limit / magnitude;
        *y = dy * limit / magnitude;
    }
    return true;
}
