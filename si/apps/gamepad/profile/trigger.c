#include "apps/gamepad/profile/trigger.h"
#include "apps/gamepad/profile/axis.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/track.h"

enum {
    LOWEST_THRESHOLD = 30,
    HIGHEST_THRESHOLD = 120,
    THRESHOLD_TICKS = 30, /* A trigger held this long needs no movement. */
    RELEASE_LEVEL = 30,
    SMOOTHING = 6,
    AUXILIARY_SCALE = 256
};

/* A threshold crossing is visible before the age check. A held
 * trigger can then assert the gate again even if another sample
 * cleared it in between. */
static inline uint8_t trigger_state(Mapper *mapper, MotionTrack *track, uint8_t axis)
{
    const MappingState *state = &mapper->state;
    volatile uint8_t *gate = &track->engaged;
    uint8_t triggered = *gate;
    if (triggered)
        return triggered;
    if (track->type == MAP_THRESHOLD && track->threshold) {
        if (track->threshold < LOWEST_THRESHOLD)
            track->threshold = LOWEST_THRESHOLD;
        if (track->threshold > HIGHEST_THRESHOLD)
            track->threshold = HIGHEST_THRESHOLD;
        /* A missed threshold leaves any intervening press intact. */
        if (state->magnitude[axis] > track->threshold) {
            triggered = 1;
            *gate = 1;
        }
        if (track->ticks > THRESHOLD_TICKS) {
            triggered = 1;
            *gate = 1;
        }
    } else if (state->activity[axis] > 0) {
        triggered = 1;
        *gate = 1;
    }
    return triggered;
}

/* Take the stick's position for a contact whose button is held. */
static void hold_position(Mapper *mapper, Mapping *mapping, MotionTrack *track, unsigned invert,
                          uint8_t axis)
{
    const MappingState *state = &mapper->state;
    uint8_t triggered = trigger_state(mapper, track, axis);
    int8_t x = 0, y = 0, level = 0;
    if (triggered == 1 &&
        (mapping->axes[axis].type != MAP_DIRECTION || mapping->axes[axis].threshold)) {
        x = state->x[axis];
        y = state->y[axis];
        level = state->magnitude[axis];
    }
    if (invert == 1) {
        x = (int8_t)-x;
        y = (int8_t)-y;
    }
    track->held_x = x;
    track->held_y = y;
    track->held_magnitude = level;
}

static void smooth(MotionTrack *track, int8_t *x, int8_t *y, int8_t level)
{
    int16_t previous_x = track->dx, previous_y = track->dy;
    int16_t previous = axis_magnitude(previous_x, previous_y);
    if (level < FULL_LEVEL && level < previous) {
        *x = (int8_t)((previous_x * (SMOOTHING - 1) + *x) / SMOOTHING);
        *y = (int8_t)((previous_y * (SMOOTHING - 1) + *y) / SMOOTHING);
    }
    track->dx = (int16_t)*x;
    track->dy = (int16_t)*y;
}

void track_trigger(Mapper *mapper, Mapping *mapping, uint8_t index, unsigned invert, uint8_t axis)
{
    const MappingState *state = &mapper->state;
    MotionTrack *track = &mapper->tracks[index];
    if (track->delay) {
        track->delay--;
        return;
    }
    bool pressed = mapping_active(mapper, (int8_t)track->source) == 1;
    if (pressed)
        hold_position(mapper, mapping, track, invert, axis);
    /* A released contact goes on from the last position. */
    int8_t x = track->held_x, y = track->held_y, level = track->held_magnitude;
    if (!pressed && level < RELEASE_LEVEL) {
        track_release(mapper, index);
        return;
    }
    if (!axis_limit(track->ticks, level, &x, &y)) {
        if (!pressed) {
            track_release(mapper, index);
            return;
        }
        smooth(track, &x, &y, level);
    }
    int sx = track->scale_x, sy = track->scale_y;
    for (int8_t i = 0; i < AUXILIARY_BINDINGS; i++) {
        const AuxiliaryBinding *aux = &state->auxiliary[i];
        if (mapping_active(mapper, (int8_t)aux->source) == 1) {
            sx = sx * aux->scale / AUXILIARY_SCALE;
            sy = sy * aux->scale / AUXILIARY_SCALE;
            break;
        }
    }
    track->x = track->target_x + x * sx / GAIN_DIVISOR;
    track->y = track->target_y + y * sy / GAIN_DIVISOR;
    track->active = 1;
    track_advance(track);
}
