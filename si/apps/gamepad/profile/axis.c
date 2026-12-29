#include "apps/gamepad/profile/axis.h"
#include "apps/gamepad/profile/mapping.h"

/* GAIN stretches what is left of the travel after the dead zone back to SCALE. */
enum { FULL_TRAVEL = 115, DEAD_ZONE = 30, SCALE = 128, GAIN = 168, LAST = INT8_MAX };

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
    return (int16_t)(root - (root * root > square));
}

int8_t axis_clamp(int16_t value)
{
    if (value > LAST)
        return LAST;
    if (value < -LAST)
        return -LAST;
    return (int8_t)value;
}

int8_t axis_normalize(Mapper *mapper, unsigned index)
{
    MappingState *state = &mapper->state;
    int16_t x = (int16_t)state->x[index], y = (int16_t)state->y[index];
    int magnitude = axis_magnitude(x, y);
    int scaled_x = x * SCALE, scaled_y = y * SCALE;
    int radius = magnitude;
    int16_t level;
    if (magnitude <= FULL_TRAVEL) {
        level = (int16_t)(magnitude * SCALE / FULL_TRAVEL);
        radius = FULL_TRAVEL;
    } else {
        level = LAST;
    }
    x = (int16_t)(scaled_x / radius);
    y = (int16_t)(scaled_y / radius);
    state->x[index] = axis_clamp(x);
    state->y[index] = axis_clamp(y);
    state->magnitude[index] = axis_clamp(level);

    /* The second pass uses the unclipped coordinates, including +128
     * at the positive travel limit. */
    int8_t filtered_x = 0, filtered_y = 0, activity = 0;
    if (level > DEAD_ZONE) {
        int gain = (level - DEAD_ZONE) * GAIN;
        int16_t dx = (int16_t)(x * gain / (level * SCALE));
        int16_t dy = (int16_t)(y * gain / (level * SCALE));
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

unsigned axis_direction(int8_t x, int8_t y)
{
    int8_t horizontal = (int8_t)(x < 0 ? -x : x);
    int8_t vertical = (int8_t)(y < 0 ? -y : y);
    if (horizontal <= vertical)
        return y > 0 ? AXIS_DOWN : AXIS_UP;
    return x > 0 ? AXIS_RIGHT : AXIS_LEFT;
}

/* The gain rises with the travel in three straight pieces: half a unit for
 * each unit, then one, then two. */
void axis_curve(int16_t *x, int16_t *y, int16_t magnitude)
{
    enum { FINE_LAST = 63, MIDDLE_LAST = 99 };
    if (magnitude < 1)
        return;
    int16_t gain;
    if (magnitude <= FINE_LAST)
        gain = (int16_t)(magnitude / 2 + 6);
    else if (magnitude <= MIDDLE_LAST)
        gain = (int16_t)(magnitude - 26);
    else
        gain = (int16_t)(2 * magnitude - 126);
    *x = (int16_t)(*x * gain / magnitude);
    *y = (int16_t)(*y * gain / magnitude);
}

/* The first ticks of a contact limit its travel, so it speeds up smoothly. */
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
        limit = LAST;
    if (magnitude > limit) {
        *x = (int8_t)(dx * limit / magnitude);
        *y = (int8_t)(dy * limit / magnitude);
    }
    return true;
}
