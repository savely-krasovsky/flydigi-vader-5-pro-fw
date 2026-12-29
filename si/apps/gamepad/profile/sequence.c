#include "apps/gamepad/profile/sequence.h"
#include "apps/gamepad/profile/axis.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/track.h"

static void follow_stick(Mapper *mapper, MotionTrack *track, unsigned axis, bool reverse)
{
    const MappingState *state = &mapper->state;
    int8_t x = state->x[axis], y = state->y[axis];
    if (reverse) {
        x = (int8_t)-x;
        y = (int8_t)-y;
    }
    /* Sample the signed magnitude before engagement can be changed by a
     * pending profile update. */
    const volatile int8_t *magnitudes = state->magnitude;
    int8_t magnitude = magnitudes[axis];
    volatile MotionTrack *control = track;
    if (!control->engaged && state->activity[axis] > 0)
        track->engaged = 1;
    if (track->engaged)
        axis_limit(track->ticks, magnitude, &x, &y);
    else
        y = x = 0;

    track->x = track->target_x + x * track->scale_x / GAIN_DIVISOR;
    track->y = track->target_y + y * track->scale_y / GAIN_DIVISOR;
}

void track_sequence(Mapper *mapper, Mapping *mapping, unsigned index, unsigned type)
{
    MotionTrack *track = &mapper->tracks[index];
    if (mapping_active(mapper, (int8_t)track->cancel) == 1) {
        track_release(mapper, index);
        return;
    }
    if (type == MAP_SEQUENCE_RELEASE && mapping_active(mapper, (int8_t)track->source) == 1) {
        track->ticks = 0;
        return;
    }
    if (type == MAP_SEQUENCE_HELD && !mapping_active(mapper, (int8_t)track->source)) {
        track_release(mapper, index);
        return;
    }
    if (!track->active) {
        if (track->start_delay) {
            track->start_delay--;
            return;
        }
        track->active = 1;
    }
    if (!track->remaining) {
        track_load_step(mapper, mapping, index, (int8_t)track->next);
        return;
    }

    track->remaining--;
    switch (track->step) {
        case STEP_TOUCH:
            break;
        case STEP_DRAG:
            if (track->ticks) {
                track->x += track->dx;
                track->y += track->dy;
            }
            break;
        case STEP_LEFT:
        case STEP_LEFT_EXCLUSIVE:
            follow_stick(mapper, track, STICK_LEFT, false);
            break;
        case STEP_RIGHT:
            follow_stick(mapper, track, STICK_RIGHT, false);
            break;
        case STEP_LEFT_REVERSE:
        case STEP_LEFT_REVERSE_EXCLUSIVE:
            follow_stick(mapper, track, STICK_LEFT, true);
            break;
        case STEP_RIGHT_REVERSE:
            follow_stick(mapper, track, STICK_RIGHT, true);
            break;
        default:
            track_release(mapper, index);
            break;
    }
    track_advance(track);
}
