/* The arithmetic of the profile's axes: the integer root over its whole
 * range, the limits of a normalized stick and the speed of a new contact. */
#include "apps/gamepad/profile/axis.h"
#include "apps/gamepad/profile/mapping.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

enum { AXIS_MAX = 127, DEAD_ZONE_X = 20 };

static Mapper mapper;

static void check_magnitude(void)
{
    /* The root rounds down for every pair a stick can give. */
    for (int x = -128; x <= 128; ++x) {
        for (int y = -128; y <= 128; ++y) {
            int root = axis_magnitude(x, y), square = x * x + y * y;
            assert(root * root <= square && (root + 1) * (root + 1) > square);
        }
    }
    assert(axis_magnitude(INT16_MAX, 0) == INT16_MAX);
}

static void check_clamp(void)
{
    /* -128 is out: its opposite does not fit. */
    for (int value = INT16_MIN; value <= INT16_MAX; ++value) {
        int expected = value > AXIS_MAX ? AXIS_MAX : value < -AXIS_MAX ? -AXIS_MAX : value;
        assert(axis_clamp(value) == expected);
    }
}

static void check_direction(void)
{
    assert(axis_direction(0, -50) == AXIS_UP && axis_direction(0, 50) == AXIS_DOWN);
    assert(axis_direction(-50, 0) == AXIS_LEFT && axis_direction(50, 0) == AXIS_RIGHT);
    /* A diagonal counts as vertical. */
    assert(axis_direction(50, 50) == AXIS_DOWN && axis_direction(-50, -50) == AXIS_UP);
}

static void check_normalize(void)
{
    MappingState *state = &mapper.state;
    for (int x = -128; x <= 127; ++x) {
        for (int y = -128; y <= 127; ++y) {
            state->x[1] = axis_clamp(x);
            state->y[1] = axis_clamp(y);
            int activity = axis_normalize(&mapper, 1);
            assert(activity == state->activity[1] && activity >= 0);
            assert(state->magnitude[1] >= 0);
            /* A stick keeps its side, whatever the scale. */
            assert(state->x[1] * x >= 0 && state->y[1] * y >= 0);
            assert(state->filtered_x[1] * x >= 0 && state->filtered_y[1] * y >= 0);
        }
    }

    /* Near the centre the stick has a position but no activity. */
    state->x[0] = DEAD_ZONE_X;
    state->y[0] = 0;
    assert(axis_normalize(&mapper, 0) == 0);
    assert(state->x[0] > 0 && state->filtered_x[0] == 0);

    /* The end of the travel gives the end of the range. */
    state->x[0] = AXIS_MAX;
    state->y[0] = 0;
    axis_normalize(&mapper, 0);
    assert(state->x[0] == AXIS_MAX && state->magnitude[0] == AXIS_MAX);
}

static void check_limit(void)
{
    /* The radius a contact may reach grows with each tick after its start. */
    int reached = -1;
    for (int ticks = 0; ticks <= 5; ++ticks) {
        int8_t x = AXIS_MAX, y = 0;
        assert(axis_limit(ticks, AXIS_MAX, &x, &y));
        assert(x >= reached && y == 0);
        reached = x;
    }
    assert(reached == AXIS_MAX);

    int8_t x = 100, y = -100;
    assert(!axis_limit(6, AXIS_MAX, &x, &y) && x == 100 && y == -100);
    assert(axis_limit(3, 141, &x, &y) && x == -y && x < 100);
}

static void check_curve(void)
{
    int16_t x = 40, y = -30;
    axis_curve(&x, &y, 0);
    assert(x == 40 && y == -30);

    /* A longer deflection never gives a shorter one. */
    int previous = 0;
    for (int magnitude = 1; magnitude <= AXIS_MAX; ++magnitude) {
        x = magnitude;
        y = 0;
        axis_curve(&x, &y, magnitude);
        assert(x >= previous && y == 0);
        previous = x;
    }
}

int main(void)
{
    check_magnitude();
    check_clamp();
    check_direction();
    check_normalize();
    check_limit();
    check_curve();
    puts("Axis roots, limits, directions and curves passed");
}
