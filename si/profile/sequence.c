#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"

static void stick_step(MotionTrack *track, unsigned axis, bool invert)
{
    const MappingState *state = &controller.mapping;
    int8_t x = state->x[axis], y = state->y[axis];
    if (invert) {
        x = -x;
        y = -y;
    }
    if (!track->engaged && state->activity[axis] <= 0) {
        x = y = 0;
    } else {
        track->engaged = 1;
        axis_limit(track->ticks, state->magnitude[axis], &x, &y);
    }
    track->x = track->target_x + x * track->scale_x / 4;
    track->y = track->target_y + y * track->scale_y / 4;
}

void track_sequence(unsigned index)
{
    MotionTrack *track = &controller.tracks[index];
    if (mapping_active((int8_t)track->cancel) ||
        (track->type == MAP_SEQUENCE_HELD && !mapping_active((int8_t)track->source))) {
        track_release(index);
        return;
    }
    if (track->type == MAP_SEQUENCE_RELEASE && mapping_active((int8_t)track->source)) {
        track->ticks = 0;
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
        track_load_step(index, track->next);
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
            stick_step(track, 0, false);
            break;
        case STEP_RIGHT:
            stick_step(track, 1, false);
            break;
        case STEP_LEFT_REVERSE:
        case STEP_LEFT_REVERSE_EXCLUSIVE:
            stick_step(track, 0, true);
            break;
        case STEP_RIGHT_REVERSE:
            stick_step(track, 1, true);
            break;
        default:
            track_release(index);
            break;
    }
    track_advance(track);
}
