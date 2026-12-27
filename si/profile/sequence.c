#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"

static void stick_step(MotionTrack *track, unsigned step)
{
    const MappingState *state = &controller.mapping;
    unsigned axis = step == STEP_RIGHT || step == STEP_RIGHT_REVERSE;
    /* Capture the magnitude with the coordinates. The engagement byte
     * shares storage with the activation delay of other track types. */
    int8_t x = state->x[axis], y = state->y[axis];
    int8_t magnitude = state->magnitude[axis];
    if (step == STEP_LEFT_REVERSE || step == STEP_LEFT_REVERSE_EXCLUSIVE ||
        step == STEP_RIGHT_REVERSE) {
        x = -x;
        y = -y;
    }

    if (!track->engaged && state->activity[axis] > 0)
        track->engaged = 1;
    if (track->engaged)
        axis_limit(track->ticks, magnitude, &x, &y);
    else
        x = y = 0;

    track->x = track->target_x + x * track->scale_x / 4;
    track->y = track->target_y + y * track->scale_y / 4;
}

void track_sequence(unsigned index, unsigned type)
{
    MotionTrack *track = &controller.tracks[index];
    if (mapping_active(track->cancel) == 1 ||
        (type == MAP_SEQUENCE_HELD && !mapping_active(track->source))) {
        track_release(index);
        return;
    }
    if (type == MAP_SEQUENCE_RELEASE && mapping_active(track->source) == 1) {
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
        case STEP_RIGHT:
        case STEP_LEFT_REVERSE:
        case STEP_RIGHT_REVERSE:
        case STEP_LEFT_EXCLUSIVE:
        case STEP_LEFT_REVERSE_EXCLUSIVE:
            stick_step(track, track->step);
            break;
        default:
            track_release(index);
            break;
    }
    track_advance(track);
}
