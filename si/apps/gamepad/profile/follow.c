#include "apps/gamepad/profile/follow.h"
#include "apps/gamepad/profile/axis.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/track.h"

enum {
    SLOW_DIVISOR = 12, /* A held modifier makes the movement three times finer. */
    PULSE_FIRST = 7,   /* The ticks of a pulse in which the contact is down. */
    PULSE_LAST = 12,
    SMOOTHING = 10
};

/* Direct motion samples the gain for each coordinate. Trigger movement
 * instead uses the gain pair selected by its auxiliary binding. */
static inline void position(MotionTrack *track, int x, int y)
{
    track->x = track->target_x + x * track->scale_x / GAIN_DIVISOR;
    track->y = track->target_y + y * track->scale_y / GAIN_DIVISOR;
}

static int ramp_limit(int ticks, int ramp)
{
    if (ticks < ramp)
        return 2;
    return ticks < ramp + 1 ? 16 : INT8_MAX;
}

static int ease_limit(unsigned ticks)
{
    if (ticks == 0)
        return 0;
    if (ticks == 1)
        return 2;
    return ticks < 3 ? 4 : INT8_MAX;
}

static int follow_divisor(Mapper *mapper, const MappingState *state)
{
    int8_t modifier = (int8_t)state->modifier;
    if (modifier < 0)
        return GAIN_DIVISOR;
    uint8_t pressed = state->use_bank == 1 ? mapping_bank(mapper, (uint8_t)modifier)
                                           : mapping_active(mapper, modifier);
    return pressed == 1 ? SLOW_DIVISOR : GAIN_DIVISOR;
}

/* Each coordinate wraps to a signed halfword before the midpoint is taken. */
static uint16_t midpoint(int16_t a, int16_t b)
{
    return (a + b) / 2;
}

void track_follow(Mapper *mapper, Mapping *mapping, uint8_t index, unsigned axis)
{
    const AxisBinding *binding = &mapping->axes[axis];
    MappingState *state = &mapper->state;
    MotionTrack *track = &mapper->tracks[index];
    if (!state->active_ticks[axis]) {
        track_release(mapper, index);
        return;
    }

    if (!track->active && track->delay) {
        track->delay--;
        if (state->activity[axis] > FULL_LEVEL) {
            track->delay = 0;
            track->active = 1;
        }
        int x = (int)state->filtered_x[axis], y = (int)state->filtered_y[axis];
        position(track, x, y);
        return;
    }

    /* Delayed bindings bypass the three-stage movement ramp. */
    int16_t x, y;
    int8_t level;
    if (binding->delay) {
        x = (int16_t)state->filtered_x[axis];
        y = (int16_t)state->filtered_y[axis];
        level = state->activity[axis];
    } else {
        uint8_t ramp = binding->ramp <= 1 ? 1 : binding->ramp - 1;
        int limit = ramp_limit(track->ticks, ramp);
        int strength = (int)state->activity[axis];
        x = (int16_t)state->filtered_x[axis];
        y = (int16_t)state->filtered_y[axis];
        if (strength > limit) {
            x = (int16_t)(x * limit / strength);
            y = (int16_t)(y * limit / strength);
        }
        level = (int8_t)strength;
    }
    if (level >= binding->threshold || !track->followed) {
        if (level >= binding->threshold)
            track->followed = 1;
        int divisor = follow_divisor(mapper, state);
        int16_t target_x = (int16_t)(track->target_x + x * track->scale_x / divisor);
        int16_t target_y = (int16_t)(track->target_y + y * track->scale_y / divisor);
        track->x = midpoint((int16_t)track->x, target_x);
        track->y = midpoint((int16_t)track->y, target_y);
    }
    track->active = 1;
    if (!axis && state->pulse_ticks) {
        track->active = state->pulse_ticks >= PULSE_FIRST && state->pulse_ticks <= PULSE_LAST;
        state->pulse_ticks--;
    }
    track_advance(track);
}

void track_ease(Mapper *mapper, uint8_t index, unsigned axis)
{
    const MappingState *state = &mapper->state;
    MotionTrack *track = &mapper->tracks[index];
    if (!state->active_ticks[axis]) {
        track_release(mapper, index);
        return;
    }
    if (!track->active) {
        if (track->delay) {
            track->delay--;
            return;
        }
        track->active = 1;
        track->ticks = 0;
        track->x = track->target_x;
        track->y = track->target_y;
        return;
    }

    /* Easing uses the starting tick and the previous signed deltas
     * throughout one sample. */
    uint16_t ticks = track->ticks;
    int limit = ease_limit(ticks);
    int level = (int)state->activity[axis];
    int16_t x = (int16_t)state->filtered_x[axis], y;
    if (level > limit) {
        y = (int16_t)state->filtered_y[axis];
        x = (int16_t)(x * limit / level);
        y = (int16_t)(y * limit / level);
    } else {
        int16_t previous_x = track->dx, previous_y = track->dy;
        y = (int16_t)state->filtered_y[axis];
        int16_t previous = axis_magnitude(previous_x, previous_y);
        bool fast = level >= FULL_LEVEL;
        if (level < previous && !fast) {
            x = (int16_t)((previous_x * (SMOOTHING - 1) + x) / SMOOTHING);
            y = (int16_t)((previous_y * (SMOOTHING - 1) + y) / SMOOTHING);
        }
    }
    position(track, x, y);
    track->dx = x;
    track->dy = y;
    track->active = 1;
    if (ticks < UINT8_MAX)
        track->ticks = ticks + 1;
}
