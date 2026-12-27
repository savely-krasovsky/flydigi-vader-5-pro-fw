#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"

/* A threshold crossing is visible before the age check. A held
 * trigger can then assert the gate again even if another sample
 * cleared it in between. */
static inline uint8_t trigger_state(MotionTrack *track, uint8_t axis)
{
    const MappingState *state = &controller.mapping;
    volatile uint8_t *gate = &track->engaged;
    uint8_t triggered = *gate;
    if (triggered)
        return triggered;
    if (track->type == MAP_THRESHOLD && track->threshold) {
        if (track->threshold < 30)
            track->threshold = 30;
        if (track->threshold > 120)
            track->threshold = 120;
        /* A missed threshold leaves any intervening press intact. */
        if (state->magnitude[axis] > track->threshold) {
            triggered = 1;
            *gate = 1;
        }
        if (track->ticks > 30) {
            triggered = 1;
            *gate = 1;
        }
    } else if (state->activity[axis] > 0) {
        triggered = 1;
        *gate = 1;
    }
    return triggered;
}

void track_trigger(uint8_t index, unsigned invert, uint8_t axis)
{
    const MappingState *state = &controller.mapping;
    MotionTrack *track = &controller.tracks[index];
    if (track->delay) {
        track->delay--;
        return;
    }
    bool pressed = false;
    int8_t x, y, level;
    if (mapping_active(track->source) == 1) {
        uint8_t triggered = trigger_state(track, axis);
        x = 0;
        y = 0;
        level = 0;
        if (triggered == 1 && (startup.mapping.axes[axis].type != MAP_DIRECTION ||
                               startup.mapping.axes[axis].threshold)) {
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
        int8_t dx = x, dy;
        if (level < 115 && level < previous) {
            dx = (previous_x * 5 + dx) / 6;
            dy = (previous_y * 5 + y) / 6;
            x = dx;
            y = dy;
        } else
            dy = y;
        track->dx = dx;
        track->dy = dy;
    }
    int sx = track->scale_x, sy = track->scale_y;
    for (int8_t i = 0; i < 3; i++) {
        const AuxiliaryBinding *aux = &state->auxiliary[i];
        if (mapping_active(aux->source) == 1) {
            sx = sx * aux->scale / 256;
            sy = sy * aux->scale / 256;
            break;
        }
    }
    track->x = track->target_x + x * sx / 4;
    track->y = track->target_y + y * sy / 4;
    track->active = 1;
    track_advance(track);
}
