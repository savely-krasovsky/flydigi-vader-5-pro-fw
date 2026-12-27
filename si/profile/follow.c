#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"

static void position(MotionTrack *track, int x, int y, int scale_x, int scale_y)
{
    track->x = track->target_x + x * scale_x / 4;
    track->y = track->target_y + y * scale_y / 4;
}

/* Each coordinate wraps to a signed halfword before the midpoint is taken. */
static uint16_t midpoint(int16_t a, int16_t b)
{
    return (a + b) / 2;
}

static bool modifier_pressed(const MappingState *state)
{
    int8_t modifier = state->modifier;
    if (modifier < 0)
        return false;
    if (state->use_bank == 1)
        return mapping_bank(modifier) == 1;
    return mapping_active(modifier) == 1;
}

void track_follow(unsigned index, unsigned axis)
{
    const AxisBinding *binding = &mapping.axes[axis];
    MappingState *state = &controller.mapping;
    MotionTrack *track = &controller.tracks[index];
    if (!state->active_ticks[axis]) {
        track_release(index);
        return;
    }
    int x = state->filtered_x[axis], y = state->filtered_y[axis], level = state->activity[axis];
    if (!track->active && track->delay) {
        track->delay--;
        if (level >= 116) {
            track->delay = 0;
            track->active = 1;
        }
        position(track, x, y, track->scale_x, track->scale_y);
        return;
    }
    if (!binding->delay) {
        unsigned ramp = binding->ramp > 1 ? binding->ramp - 1 : 1;
        int limit = track->ticks < ramp ? 2 : track->ticks == ramp ? 16 : 127;
        if (level > limit) {
            x = x * limit / level;
            y = y * limit / level;
        }
    }
    if (level >= binding->threshold || !track->followed) {
        if (level >= binding->threshold)
            track->followed = 1;
        int divisor = modifier_pressed(state) ? 12 : 4;
        track->x = midpoint(track->x, track->target_x + x * track->scale_x / divisor);
        track->y = midpoint(track->y, track->target_y + y * track->scale_y / divisor);
    }
    track->active = 1;
    if (!axis && state->pulse_ticks) {
        track->active = state->pulse_ticks >= 7 && state->pulse_ticks <= 12;
        state->pulse_ticks--;
    }
    track_advance(track);
}

void track_ease(unsigned index, unsigned axis)
{
    const MappingState *state = &controller.mapping;
    MotionTrack *track = &controller.tracks[index];
    if (!state->active_ticks[axis]) {
        track_release(index);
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
    int limit = ticks == 0 ? 0 : ticks == 1 ? 2 : ticks < 3 ? 4 : 127;
    int level = state->activity[axis];
    int16_t x = state->filtered_x[axis], y;
    if (level > limit) {
        y = state->filtered_y[axis];
        x = x * limit / level;
        y = y * limit / level;
    } else {
        int16_t previous_x = track->dx, previous_y = track->dy;
        y = state->filtered_y[axis];
        int16_t previous = axis_magnitude(previous_x, previous_y);
        if (level < 115 && level < previous) {
            x = (previous_x * 9 + x) / 10;
            y = (previous_y * 9 + y) / 10;
        }
    }
    position(track, x, y, track->scale_x, track->scale_y);
    track->dx = x;
    track->dy = y;
    track->active = 1;
    if (ticks < UINT8_MAX)
        track->ticks = ticks + 1;
}

static void engage(MotionTrack *track, unsigned axis)
{
    const MappingState *state = &controller.mapping;
    if (track->type == MAP_THRESHOLD && track->threshold) {
        if (track->threshold < 30)
            track->threshold = 30;
        if (track->threshold > 120)
            track->threshold = 120;
        track->engaged = state->magnitude[axis] > track->threshold || track->ticks > 30;
    } else if (state->activity[axis] > 0) {
        track->engaged = 1;
    }
}

void track_trigger(unsigned index, unsigned invert, unsigned axis)
{
    const AxisBinding *binding = &mapping.axes[axis];
    const MappingState *state = &controller.mapping;
    MotionTrack *track = &controller.tracks[index];
    if (track->delay) {
        track->delay--;
        return;
    }
    bool pressed = false;
    int8_t x, y, level;
    if (mapping_active(track->source) == 1) {
        if (!track->engaged)
            engage(track, axis);
        x = 0;
        y = 0;
        level = 0;
        if (track->engaged == 1 && (binding->type != MAP_DIRECTION || binding->threshold)) {
            x = state->x[axis];
            y = state->y[axis];
            level = state->magnitude[axis];
        }
        if (invert == 1) {
            x = -x;
            y = -y;
        }
        track->held_x = x;
        track->held_y = y;
        track->held_magnitude = level;
        pressed = true;
    } else {
        x = track->held_x;
        y = track->held_y;
        level = track->held_magnitude;
        if (level < 30) {
            track_release(index);
            return;
        }
    }
    if (!axis_limit(track->ticks, level, &x, &y)) {
        if (!pressed) {
            track_release(index);
            return;
        }
        int16_t previous_x = track->dx, previous_y = track->dy;
        int16_t previous = axis_magnitude(previous_x, previous_y);
        if (level < 115 && level < previous) {
            x = (previous_x * 5 + x) / 6;
            y = (previous_y * 5 + y) / 6;
        }
        track->dx = x;
        track->dy = y;
    }
    int sx = track->scale_x, sy = track->scale_y;
    for (unsigned i = 0; i < 3; i++) {
        const AuxiliaryBinding *aux = &state->auxiliary[i];
        if (mapping_active(aux->source) == 1) {
            sx = sx * aux->scale / 256;
            sy = sy * aux->scale / 256;
            break;
        }
    }
    position(track, x, y, sx, sy);
    track->active = 1;
    track_advance(track);
}
